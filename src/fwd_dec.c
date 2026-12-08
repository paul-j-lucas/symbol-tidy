/*
**      symbol-tidy -- Symbol tidier
**      src/fwd_dec.c
**
**      Copyright (C) 2026  Paul J. Lucas
**
**      This program is free software: you can redistribute it and/or modify
**      it under the terms of the GNU General Public License as published by
**      the Free Software Foundation, either version 3 of the License, or
**      (at your option) any later version.
**
**      This program is distributed in the hope that it will be useful,
**      but WITHOUT ANY WARRANTY; without even the implied warranty of
**      MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**      GNU General Public License for more details.
**
**      You should have received a copy of the GNU General Public License
**      along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/**
 * @file
 * Defines functions for finding and printing unneeded forward function
 * declarations within a single translation unit.
 */

// local
#include "pjl_config.h"
#include "fwd_dec.h"
#include "array.h"
#include "clang_util.h"
#include "color.h"
#include "fnv1a.h"
#include "hash_table.h"
#include "options.h"
#include "path_util.h"
#include "source.h"
#include "symbol-tidy.h"
#include "symbol.h"
#include "util.h"
#include "verbose.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

/// @endcond

/**
 * @addtogroup tidy-fwd-dec-group
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct fwd_dec        fwd_dec;
typedef struct redundant_dec  redundant_dec;
typedef struct statistics     statistics;

////////// structs ////////////////////////////////////////////////////////////

/**
 * A possibly unneeded forward declaration.
 *
 * @remarks All `*_visit_id` members are values of \ref
 * symbols_visit_data::visit_id, which starts at 1, so 0 means "not seen."
 */
struct fwd_dec {
  CXCursor  canon_csr;                  ///< Canonical cursor (the hash key).
  CXCursor  dec_csr;                    ///< The forward declaration itself.
  unsigned  dec_visit_id;               ///< Where it was declared.
  CXCursor  def_csr;                    ///< The definition, if any.
  unsigned  def_visit_id;               ///< Where it was defined, if at all.
  unsigned  first_ref_visit_id;         ///< Where first referenced, if at all.
  bool      has_attributes;             ///< Declaration has attributes?
  bool      in_linkage_spec;            ///< Declaration in linkage spec?
  bool      is_internal_linkage;        ///< Has internal linkage?
  bool      is_redundant;               ///< Is this declaration redundant?
};

/**
 * Forward declaration statistics (in addition to the typical ones for
 * fwd_dec_set).
 */
struct statistics {
  /**
   * Statistics for \ref fwd_dec_set.
   */
  struct stats_fwd_dec_set {
    /// The maximum load factor of \ref fwd_dec_set among all translation units.
    double    max_lf;

    /// The maximum size of \ref fwd_dec_set among all translation units.
    unsigned  max_size;
  } fwd_dec_set;
};

/**
 * A function declaration that's redundant with an earlier one in a different
 * location (usually another header).
 */
struct redundant_dec {
  CXFileUniqueID  dec_fuid;             ///< File's unique ID.
  unsigned        dec_line;             ///< Line declared on.
  unsigned        dec_col;              ///< Column declared at.
  bool            is_printed;           ///< Printed yet?

  //
  // The rest are valid only while is_printed is `false`.
  //
  CXCursor        dec_csr;              ///< The redundant declaration.
  CXFile          dec_file;             ///< The declaration's file.
  unsigned        dec_visit_id;         ///< Where it was visited.
  CXFile          canon_file;           ///< First declaration's file.
  unsigned        canon_line;           ///< First declaration's line.
  unsigned        canon_col;            ///< First declaration's column.
};

////////// local functions ////////////////////////////////////////////////////

static void const*  ht_table_get_any( hash_table_t const* );
static void         stats_print( verbose_stat_ctx* );

////////// local variables ////////////////////////////////////////////////////

/**
 * Redundant redeclarations for the current translation unit, i.e., ones that
 * are never a function's first declaration.
 */
static array_t        fwd_dec_redundant = ARRAY_INIT( sizeof(fwd_dec) );

/**
 * The set of possibly unneeded forward declarations for the current
 * translation unit.
 */
static hash_table_t   fwd_dec_set;

/**
 * The set of redundant declarations seen by all translation units, keyed by
 * location, so each is recorded (and reported) only once.
 */
static hash_table_t   redundant_dec_set;

static statistics     stats;            ///< Forward declaration statistics.

////////// local functions ////////////////////////////////////////////////////

/**
 * Compares two fwd_dec objects by their canonical cursors.
 *
 * @param i_fwd The first fwd_dec.
 * @param j_fwd The second fwd_dec.
 * @return Returns 0 only if the cursors are equal.
 */
NODISCARD
static int fwd_dec_cmp( fwd_dec const *i_fwd, fwd_dec const *j_fwd ) {
  return !clang_equalCursors( i_fwd->canon_csr, j_fwd->canon_csr );
}

/**
 * Compares two fwd_dec objects by where they were declared.
 *
 * @param i_fwd The first fwd_dec.
 * @param j_fwd The second fwd_dec.
 * @return Returns an integer less than, equal to, or greater than 0.
 */
NODISCARD
static int fwd_dec_cmp_by_visit_id( fwd_dec const *i_fwd,
                                    fwd_dec const *j_fwd ) {
  assert( i_fwd != NULL );
  assert( j_fwd != NULL );

  if ( i_fwd->dec_visit_id < j_fwd->dec_visit_id )
    return -1;
  if ( i_fwd->dec_visit_id > j_fwd->dec_visit_id )
    return 1;
  return 0;
}

/**
 * Finds the fwd_dec for \a canon_csr, if any.
 *
 * @param canon_csr The canonical cursor to find.
 * @return Returns the fwd_dec or NULL if there isn't one.
 */
NODISCARD
static fwd_dec* fwd_dec_find( CXCursor canon_csr ) {
  fwd_dec const find_fwd = { .canon_csr = canon_csr };
  ht_entry_t const *const entry = ht_table_find( &fwd_dec_set, &find_fwd );
  return entry != NULL ? HT_DINT( entry ) : NULL;
}

/**
 * Hashes a fwd_dec by its canonical cursor.
 *
 * @param fwd The fwd_dec to hash.
 * @return Returns said hash.
 */
NODISCARD
static fnv1a_t fwd_dec_hash( fwd_dec const *fwd ) {
  return clang_hashCursor( fwd->canon_csr );
}

/**
 * Gets whether \a fwd is a necessary forward declaration.
 *
 * @remarks
 * @parblock
 * A forward declaration is necessary if the function is referenced and either:
 *
 *  + The reference is before its definition; or:
 *  + Isn’t defined in this translation unit.
 *
 * @endparblock
 *
 * @note A function with internal linkage and no references at all is _not_
 * reported since it will be reported as an unused symbol.
 *
 * @param fwd The fwd_dec to check.
 * @return Returns `true` only if \a fwd is necessary.
 */
NODISCARD
static bool fwd_dec_is_necessary( fwd_dec const *fwd ) {
  if ( fwd->def_visit_id == 0 ) {
    //
    // The function isn't defined in this translation unit.
    //
    if ( fwd->first_ref_visit_id == 0 ) {
      //
      // Nothing references it, so the declaration is unneeded.
      //
      return false;
    }
    else {
      //
      // It's referenced, so the declaration is necessary.
      //
      // For a function with external linkage, it's presumably defined in
      // another translation unit; for one with internal linkage, the missing
      // definition is a link-time error.
      //
      return true;
    }
  }

  //
  // A definition always comes after a declaration. A fwd_dec is created when a
  // function's first declaration is visited, and fwd_dec_visit_def() ignores
  // definitions that come before it because no fwd_dec exists yet.
  //
  assert( fwd->def_visit_id > fwd->dec_visit_id );

  if ( fwd->first_ref_visit_id == 0 ) {
    //
    // The function is never referenced in this translation unit.
    //
    if ( fwd->is_internal_linkage ) {
      //
      // Since the function has internal linkage, it's never used, so it will
      // be reported as an unused symbol, so return true here to pretend it's
      // needed so it won't also be reported as unneeded, i.e., reported twice.
      //
      return true;
    }
    else {
      //
      // Since it has external linkage, another translation unit may reference
      // it, so it may not reported as unused, so return the truth that its
      // forward declaration is really unneeded.
      //
      return false;
    }
  }

  if ( fwd->first_ref_visit_id > fwd->def_visit_id ) {
    //
    // The function is referenced and defined in this translation unit, and
    // the first (earliest) reference comes after the definition, so no
    // reference between the declaration and the definition needs the
    // declaration to be visible.
    //
    return false;
  }

  //
  // The first reference comes before the definition, so the declaration is
  // necessary.
  //
  return true;
}

/**
 * Cleans-up all forward declarations.
 */
static void fwd_decs_cleanup( void ) {
  if ( IS_VERBOSE( STATISTICS ) && stats.fwd_dec_set.max_size > 0 )
    verbose_print_statistics( &stats_print );

  ht_table_cleanup( &fwd_dec_set, /*free_fn=*/NULL );
  ht_table_cleanup( &redundant_dec_set, /*free_fn=*/NULL );
}

/**
 * Resets forward declarations for another translation unit.
 */
static void fwd_decs_reset( void ) {
  array_cleanup( &fwd_dec_redundant, /*free_fn=*/NULL );

  if ( fwd_dec_set.size == 0 )
    return;
  if ( !IS_VERBOSE( STATISTICS ) )
    goto skip;

  // LCOV_EXCL_START
  fwd_dec const *fwd = NULL;

  double const lf = ht_table_load_factor( &fwd_dec_set );
  if ( lf > stats.fwd_dec_set.max_lf ) {
    stats.fwd_dec_set.max_lf = lf;
    fwd = ht_table_get_any( &fwd_dec_set );
  }

  if ( fwd_dec_set.size > stats.fwd_dec_set.max_size ) {
    stats.fwd_dec_set.max_size = fwd_dec_set.size;
    if ( fwd == NULL )
      fwd = ht_table_get_any( &fwd_dec_set );
  }
  // LCOV_EXCL_STOP

skip:
  ht_table_clear( &fwd_dec_set, /*free_fn=*/NULL );
}

// LCOV_EXCL_START -- called only by fwd_decs_reset() when printing statistics
/**
 * Gets the data of an arbitrary entry of \a table.
 *
 * @param table The hash table to get an entry of.
 * @return Returns a pointer to the data of an arbitrary entry of \a table or
 * NULL if \a table is empty.
 */
static void const* ht_table_get_any( hash_table_t const *table ) {
  assert( table != NULL );
  ht_iterator_t it;
  ht_iterator_init( &it, table );
  return ht_iterator_next( &it );
}
// LCOV_EXCL_STOP

/**
 * Prints \a line and \a col.
 *
 * @param line The line to print.
 * @param col The column to print.
 *
 * @sa print_line_col_aligned()
 */
static void print_line_col( unsigned line, unsigned col ) {
  color_start( stderr, sgr_locus );
  EPRINTF( "%u", line );
  color_end( stderr, sgr_locus );
  EPUTC( ',' );
  color_start( stderr, sgr_locus );
  EPRINTF( "%u", col );
  color_end( stderr, sgr_locus );
}

/**
 * Prints \a line and \a col, aligned.
 *
 * @param line The line to print.
 * @param col The column to print.
 *
 * @sa print_line_col()
 */
static void print_line_col_aligned( unsigned line, unsigned col ) {
  color_start( stderr, sgr_locus );
  EPRINTF( "%5u", line );
  color_end( stderr, sgr_locus );
  EPUTC( ',' );
  color_start( stderr, sgr_locus );
  EPRINTF( "%2u", col );
  color_end( stderr, sgr_locus );
}

/**
 * Compares two redundant_dec objects.
 *
 * @param i_rdec The first redundant_dec.
 * @param j_rdec The second redundant_dec.
 * @return Returns a number less than 0, 0, or greater than 0 if \a i_rdec is
 * less than, equal to, or greater than \a j_rdec, respectively.
 *
 * @sa redundant_dec_cmp_by_visit_id()
 */
NODISCARD
static int redundant_dec_cmp( redundant_dec const *i_rdec,
                              redundant_dec const *j_rdec ) {
  assert( i_rdec != NULL );
  assert( j_rdec != NULL );

  int cmp = tidy_FileUniqueID_cmp( &i_rdec->dec_fuid, &j_rdec->dec_fuid );
  if ( cmp != 0 )
    return cmp;

  cmp = (i_rdec->dec_line > j_rdec->dec_line) -
        (i_rdec->dec_line < j_rdec->dec_line);
  if ( cmp != 0 )
    return cmp;

  return  (i_rdec->dec_col > j_rdec->dec_col) -
          (i_rdec->dec_col < j_rdec->dec_col);
}

/**
 * Compares two redundant_dec objects by \ref redundant_dec::dec_visit_id
 * "dec_visit_id".
 *
 * @param i_rdec The first redundant_dec.
 * @param j_rdec The second redundant_dec.
 * @return Returns a number less than 0, 0, or greater than 0 if the \ref
 * redundant_dec::dec_visit_id "dec_visit_id" of \a i_rdec is less than, equal
 * to, or greater than the \ref redundant_dec::dec_visit_id "dec_visit_id" of
 * \a j_rdec, respectively.
 *
 * @sa redundant_dec_cmp()
 */
NODISCARD
static int redundant_dec_cmp_by_visit_id( redundant_dec const *i_rdec,
                                          redundant_dec const *j_rdec ) {
  return (i_rdec->dec_visit_id > j_rdec->dec_visit_id) -
         (i_rdec->dec_visit_id < j_rdec->dec_visit_id);
}

/**
 * Calculates the hash of \a rdec.
 *
 * @param rdec The redundant_dec to calculate the hash for.
 * @return Returns said hash.
 */
NODISCARD
static ht_hash_val_t redundant_dec_hash( redundant_dec const *rdec ) {
  fnv1a_t hash = tidy_FileUniqueID_hash( &rdec->dec_fuid );
  hash = FNV1A_PRIME * (hash ^ STATIC_CAST( fnv1a_t, rdec->dec_line ));
  hash = FNV1A_PRIME * (hash ^ STATIC_CAST( fnv1a_t, rdec->dec_col ));
  return STATIC_CAST( ht_hash_val_t, hash );
}

// LCOV_EXCL_START
/**
 * Prints statistics for forward declarations.
 *
 * @param vsc The verbose_stat_ctx to use.
 */
static void stats_print( verbose_stat_ctx *vsc ) {
  verbose_statf( vsc, "forward declaration set:\n" );

  verbose_statf( vsc,
    "rds-load-factor = " TIDY_STAT_LF_FMT "\n",
    ht_table_load_factor( &redundant_dec_set )
  );
  verbose_statf( vsc, "rds-size = %u\n", redundant_dec_set.size );

  verbose_statf( vsc,
    "fds-max-load-factor = " TIDY_STAT_LF_FMT "\n", stats.fwd_dec_set.max_lf
  );
  verbose_statf( vsc, "fds-max-size = %u\n", stats.fwd_dec_set.max_size );
}
// LCOV_EXCL_STOP

////////// extern functions ///////////////////////////////////////////////////

static void print_path( CXFile file ) {
  CXString const path_cxs = clang_getFileName( file );
  color_start( stderr, sgr_locus );
  EPRINTF( "\"%s\"", path_no_dot_slash( clang_getCString( path_cxs ) ) );
  color_end( stderr, sgr_locus );
  clang_disposeString( path_cxs );
}

void fwd_dec_maybe_redundant( CXCursor fn_csr, symbols_visit_data const *svd ) {
  assert( svd != NULL );

  CXCursor const canon_csr = clang_getCanonicalCursor( fn_csr );
  if ( clang_equalCursors( fn_csr, canon_csr ) )
    return;                             // the first declaration

  CXSourceLocation const dec_loc = clang_getCursorLocation( fn_csr );
  CXSourceLocation const canon_loc = clang_getCursorLocation( canon_csr );

  if ( clang_Location_isInSystemHeader( dec_loc ) ||
       clang_Location_isInSystemHeader( canon_loc ) ) {
    return;
  }
  if ( clang_Location_isFromMainFile( canon_loc ) )
    return;                             // fwd_dec_maybe_unneeded() handles it
  if ( !tidy_Cursor_inFileScope( fn_csr ) || tidy_Cursor_inMacro( fn_csr ) )
    return;
  if ( tidy_Cursor_hasAnyAttr( fn_csr ) )
    return;                             // the redeclaration adds something
  if ( tidy_Cursor_redeclarationAffectsInline( fn_csr, canon_csr ) )
    return;                             // e.g., extern inline
  if ( tidy_spellingLocation_isEqual( dec_loc, canon_loc ) )
    return;                             // same header included twice

  CXFile    dec_file;
  unsigned  dec_line, dec_col;
  clang_getSpellingLocation(
    dec_loc, &dec_file, &dec_line, &dec_col, /*offset=*/NULL
  );

  redundant_dec new_rdec = {
    .dec_fuid = tidy_getFileUniqueID( dec_file ),
    .dec_line = dec_line,
    .dec_col = dec_col
  };
  ht_insert_rv_t const hti =
    ht_table_insert( &redundant_dec_set, &new_rdec, sizeof new_rdec );
  if ( !hti.inserted )
    return;

  redundant_dec *const rdec = HT_DINT( hti.entry );
  rdec->dec_csr = fn_csr;
  rdec->dec_file = dec_file;
  rdec->dec_visit_id = svd->visit_id;
  clang_getSpellingLocation(
    canon_loc, &rdec->canon_file, &rdec->canon_line, &rdec->canon_col,
    /*offset=*/NULL
  );
}

void fwd_dec_maybe_unneeded( CXCursor fn_csr, symbols_visit_data const *svd ) {
  CXSourceLocation const fn_loc = clang_getCursorLocation( fn_csr );
  if ( !clang_Location_isFromMainFile( fn_loc ) )
    return;
  if ( !tidy_Cursor_inFileScope( fn_csr ) )
    return;
  if ( tidy_Cursor_inMacro( fn_csr ) )
    return;

  CXCursor const canon_csr = clang_getCanonicalCursor( fn_csr );
  CXSourceLocation const canon_loc = clang_getCursorLocation( canon_csr );
  bool const is_redundant = !clang_equalCursors( fn_csr, canon_csr );

  if ( is_redundant && !clang_Location_isFromMainFile( canon_loc ) )
    return;

  assert( svd != NULL );

  fwd_dec new_fwd = {
    .canon_csr = canon_csr,
    .dec_csr = fn_csr,
    .dec_visit_id = svd->visit_id,
    .has_attributes = tidy_Cursor_hasAnyAttr( fn_csr ),
    .in_linkage_spec = tidy_Cursor_inLinkageSpec( fn_csr ),
    .is_internal_linkage = !tidy_Cursor_isExternalLinkage( fn_csr ),
    .is_redundant = is_redundant
  };

  if ( is_redundant ) {
    new_fwd.def_csr = canon_csr;
    *(fwd_dec*)array_push_back( &fwd_dec_redundant ) = new_fwd;
  }
  else {
    ht_table_insert( &fwd_dec_set, &new_fwd, sizeof new_fwd );
  }
}

void fwd_dec_visit_ref( CXCursor ref_csr, symbols_visit_data const *svd ) {
  if ( fwd_dec_set.size == 0 )
    return;                             // fast path: no candidates

  ref_csr = clang_getCanonicalCursor( ref_csr );
  fwd_dec *const fwd = fwd_dec_find( ref_csr );
  if ( fwd == NULL || fwd->first_ref_visit_id > 0 )
    return;

  assert( svd != NULL );
  fwd->first_ref_visit_id = svd->visit_id;
}

void fwd_dec_visit_def( CXCursor fn_csr, symbols_visit_data const *svd ) {
  if ( fwd_dec_set.size == 0 )
    return;                             // fast path: no candidates

  CXCursor const canon_fn_csr = clang_getCanonicalCursor( fn_csr );
  fwd_dec *const fwd = fwd_dec_find( canon_fn_csr );
  if ( fwd == NULL || fwd->def_visit_id > 0 )
    return;

  assert( svd != NULL );
  fwd->def_visit_id = svd->visit_id;
  fwd->def_csr = fn_csr;
}

void fwd_decs_init( void ) {
  ASSERT_RUN_ONCE();
  ht_table_init(
    &fwd_dec_set, HT_DINT, 2.0, 64,
    POINTER_CAST( ht_cmp_fn_t, &fwd_dec_cmp ),
    POINTER_CAST( ht_hash_fn_t, &fwd_dec_hash )
  );
  ht_table_init(
    &redundant_dec_set, HT_DINT, 2.0, 64,
    POINTER_CAST( ht_cmp_fn_t, &redundant_dec_cmp ),
    POINTER_CAST( ht_hash_fn_t, &redundant_dec_hash )
  );
  ATEXIT( &fwd_decs_cleanup );
}

unsigned fwd_decs_print_redundant( tidy_source const *source ) {
  assert( source != NULL );

  array_t redundant_dec_array = ARRAY_INIT( sizeof(redundant_dec) );

  ht_iterator_t it;
  ht_iterator_init( &it, &redundant_dec_set );
  for ( redundant_dec *rdec; (rdec = ht_iterator_next( &it )) != NULL; ) {
    if ( !rdec->is_printed ) {
      *(redundant_dec*)array_push_back( &redundant_dec_array ) = *rdec;
      rdec->is_printed = true;
    }
  } // for

  unsigned const redundant_count =
    STATIC_CAST( unsigned, redundant_dec_array.len );
  if ( redundant_count == 0 )
    goto done;

  array_qsort(
    &redundant_dec_array,
    POINTER_CAST( array_cmp_fn_t, &redundant_dec_cmp_by_visit_id )
  );

  CXFile curr_file = NULL;

  for ( size_t i = 0; i < redundant_dec_array.len; ++i ) {
    redundant_dec const *const rdec = array_at_nc( &redundant_dec_array, i );

    if ( curr_file == NULL ||
         !clang_File_isEqual( rdec->dec_file, curr_file ) ) {
      curr_file = rdec->dec_file;
      print_path( curr_file );
      EPUTS( ": " );
      color_start( stderr, sgr_warning );
      EPUTS( "warning" );
      color_end( stderr, sgr_warning );
      EPUTS( ": redundant declarations:\n" );
    }

    print_line_col_aligned( rdec->dec_line, rdec->dec_col );

    char *const fn_name = source->lang == CXLanguage_CPlusPlus ?
      tidy_Cursor_getScopedDisplayName( rdec->dec_csr ) :
      tidy_Cursor_getScopedSpelling( rdec->dec_csr );
    assert( fn_name != NULL );
    EPRINTF( " | \"%s\" (also declared at ", fn_name );
    free( fn_name );

    print_path( rdec->canon_file );
    EPUTC( ':' );
    print_line_col( rdec->canon_line, rdec->canon_col );

    EPUTS( ")\n" );
  } // for

done:
  array_cleanup( &redundant_dec_array, /*free_fn=*/NULL );
  return redundant_count;
}

unsigned fwd_decs_print_unneeded( tidy_source const *source ) {
  assert( source != NULL );

  unsigned unneeded_count = STATIC_CAST( unsigned, fwd_dec_redundant.len );

  ht_iterator_t it;
  ht_iterator_init( &it, &fwd_dec_set );
  for ( fwd_dec const *fwd; (fwd = ht_iterator_next( &it )) != NULL; ) {
    if ( !fwd_dec_is_necessary( fwd ) )
      ++unneeded_count;
  } // for

  if ( unneeded_count == 0 )
    goto done;

  array_t fwd_array = ARRAY_INIT( sizeof(fwd_dec) );
  array_reserve( &fwd_array, unneeded_count );

  for ( size_t i = 0; i < fwd_dec_redundant.len; ++i ) {
    fwd_dec const *const fwd = array_at_nc( &fwd_dec_redundant, i );
    *(fwd_dec*)array_push_back( &fwd_array ) = *fwd;
  } // for

  ht_iterator_init( &it, &fwd_dec_set );
  for ( fwd_dec const *fwd; (fwd = ht_iterator_next( &it )) != NULL; ) {
    if ( !fwd_dec_is_necessary( fwd ) )
      *(fwd_dec*)array_push_back( &fwd_array ) = *fwd;
  } // for

  array_qsort(
    &fwd_array, POINTER_CAST( array_cmp_fn_t, &fwd_dec_cmp_by_visit_id )
  );

  fwd_dec const  *fwd = array_front_nc( &fwd_array );
  CXFile const    dec_file = tidy_getCursorLocation_File( fwd->dec_csr );

  print_path( dec_file );
  EPUTS( ": " );
  color_start( stderr, sgr_warning );
  EPUTS( "warning" );
  color_end( stderr, sgr_warning );
  EPUTS( ": unneeded declarations:\n" );

  for ( size_t i = 0; i < fwd_array.len; ++i ) {
    fwd = array_at_nc( &fwd_array, i );

    CXSourceLocation const dec_loc = clang_getCursorLocation( fwd->dec_csr );
    unsigned dec_line, dec_col;
    clang_getSpellingLocation(
      dec_loc, /*file=*/NULL, &dec_line, &dec_col, /*offset=*/NULL
    );

    char *const fn_name = source->lang == CXLanguage_CPlusPlus ?
      tidy_Cursor_getScopedDisplayName( fwd->dec_csr ) :
      tidy_Cursor_getScopedSpelling( fwd->dec_csr );
    assert( fn_name != NULL );

    print_line_col_aligned( dec_line, dec_col );
    EPRINTF( " | \"%s\"", fn_name );
    free( fn_name );

    if ( fwd->def_visit_id == 0 || fwd->is_redundant )
      goto next;

    bool const move_attributes = fwd->has_attributes;
    bool const move_linkage_spec =
      fwd->in_linkage_spec && !tidy_Cursor_inLinkageSpec( fwd->def_csr );

    if ( move_attributes || move_linkage_spec ) {
      CXSourceLocation const def_loc = clang_getCursorLocation( fwd->def_csr );
      unsigned const def_line = tidy_getSpellingLocation_Line( def_loc );
      EPUTS( " (move " );
      if ( move_attributes )
        EPUTS( "attributes" );
      if ( move_attributes && move_linkage_spec )
        EPUTS( " and " );
      if ( move_linkage_spec )
        EPUTS( "linkage specification" );
      EPUTS( " to definition at line " );
      color_start( stderr, sgr_locus );
      EPRINTF( "%u", def_line );
      color_end( stderr, sgr_locus );
      EPUTC( ')' );
    }

next:
    EPUTC( '\n' );
  } // for

  array_cleanup( &fwd_array, /*free_fn=*/NULL );

done:
  fwd_decs_reset();
  return unneeded_count;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
