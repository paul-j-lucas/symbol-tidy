/*
**      symbol-tidy -- Symbol tidier
**      src/fwd_dec.c
**
**      Copyright (C) 2026-2027  Paul J. Lucas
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
#include "cursor.h"
#include "hash_table.h"
#include "options.h"
#include "path_util.h"
#include "print.h"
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

typedef struct fwd_dec    fwd_dec;
typedef struct statistics statistics;

////////// structs ////////////////////////////////////////////////////////////

/**
 * A possibly unneeded forward declaration.
 *
 * @remarks All `*_visit_id` members are values of \ref
 * symbols_vtor_data::visit_id, which starts at 1, so 0 means "not seen."
 */
struct fwd_dec {
  CXCursor  dec_csr;                    ///< The declaration (hash key).

  /**
   * @copydoc symbols_vtor_data::visit_id
   */
  unsigned  dec_visit_id;

  CXCursor  def_csr;                    ///< The definition, if any.
  unsigned  def_visit_id;               ///< Where it was defined, if at all.
  unsigned  first_ref_visit_id;         ///< Where first referenced, if at all.
  bool      has_attributes;             ///< Declaration has attributes?
  bool      ignore_unused;              ///< Ignore unused symbols?
  bool      in_linkage_spec;            ///< Declaration in linkage spec?
  bool      is_internal_linkage;        ///< Has internal linkage?
  bool      is_unneeded;                ///< Is this declaration unneeded?
};

/**
 * Forward declaration statistics.
 */
struct statistics {
  /// The maximum load factor of \ref fwd_dec_set among all translation units.
  double    max_lf;

  /// The maximum size of \ref fwd_dec_set among all translation units.
  unsigned  max_size;
};

////////// local functions ////////////////////////////////////////////////////

static void stats_print( verbose_stat_ctx* );

////////// local variables ////////////////////////////////////////////////////

/**
 * The set of possibly unneeded forward declarations for the current
 * translation unit.
 *
 * @note Entries are \ref fwd_dec objects stored internally.
 */
static hash_table_t   fwd_dec_set;

static statistics     stats;            ///< Forward declaration statistics.

////////// local functions ////////////////////////////////////////////////////

/**
 * Compares two fwd_dec objects by their \ref fwd_dec::dec_csr "declaration
 * cursors".
 *
 * @note Unlike a traditional 3-way comparison function, this function always
 * returns 1 for "not equal" since that's all that's required by a hash_table.
 *
 * @param i_fwd The first fwd_dec.
 * @param j_fwd The second fwd_dec.
 * @return Returns 0 only if the cursors are equal and 1 otherwise.
 */
NODISCARD
static int fwd_dec_cmp( fwd_dec const *i_fwd, fwd_dec const *j_fwd ) {
  return !clang_equalCursors( i_fwd->dec_csr, j_fwd->dec_csr );
}

/**
 * Compares two fwd_dec objects by \ref fwd_dec::dec_visit_id "dec_visit_id".
 *
 * @param i_fwd The first fwd_dec.
 * @param j_fwd The second fwd_dec.
 * @return Returns a number less than 0, 0, or greater than 0 if the \ref
 * fwd_dec::dec_visit_id "dec_visit_id" of \a i_rd is less than, equal to, or
 * greater than that of \a j_rd, respectively.
 */
NODISCARD
static int fwd_dec_cmp_by_visit_id( fwd_dec const *i_fwd,
                                    fwd_dec const *j_fwd ) {
  return CMP_3WAY( i_fwd->dec_visit_id, j_fwd->dec_visit_id );
}

/**
 * Finds the fwd_dec for \a canon_csr, if any.
 *
 * @param canon_csr The canonical cursor to find.
 * @return Returns the fwd_dec or NULL if there isn't one.
 */
NODISCARD
static fwd_dec* fwd_dec_find( CXCursor canon_csr ) {
  fwd_dec const find_fwd = { .dec_csr = canon_csr };
  ht_entry_t const *const entry = ht_table_find( &fwd_dec_set, &find_fwd );
  return entry != NULL ? HT_DINT( entry ) : NULL;
}

/**
 * Hashes a fwd_dec by its declaration cursor.
 *
 * @param fwd The fwd_dec to hash.
 * @return Returns said hash.
 */
NODISCARD
static ht_hash_val_t fwd_dec_hash( fwd_dec const *fwd ) {
  return STATIC_CAST( ht_hash_val_t, clang_hashCursor( fwd->dec_csr ) );
}

/**
 * Gets whether \a fwd is a needed forward declaration.
 *
 * @remarks
 * @parblock
 * A forward declaration is needed if the function is referenced and either:
 *
 *  + The reference is before its definition; or:
 *  + Isn’t defined in this translation unit.
 *
 * @endparblock
 *
 * @note A function with internal linkage and no references at all is _not_
 * reported since it will be reported as an unused symbol (unless unused
 * symbols are being ignored in which case it's reported here instead).
 *
 * @param fwd The fwd_dec to check.
 * @return Returns `true` only if \a fwd is needed.
 */
NODISCARD
static bool fwd_dec_is_needed( fwd_dec const *fwd ) {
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
      // It's referenced, so the declaration is needed.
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
    if ( fwd->is_internal_linkage && !fwd->ignore_unused ) {
      //
      // Since the function has internal linkage, it's never used, so it will
      // be reported as an unused symbol, so return true here to pretend it's
      // needed so it won't also be reported as unneeded, i.e., reported twice.
      //
      return true;
    }
    else {
      //
      // Either the function has external linkage, so another translation unit
      // may reference it and it may not be reported as unused, or unused
      // symbols are being ignored, so it never will be.  In either case,
      // return the truth that its forward declaration is really unneeded.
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
  // needed.
  //
  return true;
}

/**
 * Cleans-up all forward declarations.
 */
static void fwd_decs_cleanup( void ) {
  // LCOV_EXCL_START
  if ( IS_VERBOSE( STATISTICS ) && stats.max_size > 0 )
    verbose_print_statistics( &stats_print );
  // LCOV_EXCL_STOP

  ht_table_cleanup( &fwd_dec_set, /*free_fn=*/NULL );
}

/**
 * Clears forward declarations for another translation unit.
 */
static void fwd_decs_clear( void ) {
  if ( fwd_dec_set.size == 0 )
    return;

  if ( IS_VERBOSE( STATISTICS ) ) {
    // LCOV_EXCL_START
    double const lf = ht_table_load_factor( &fwd_dec_set );
    if ( lf > stats.max_lf )
      stats.max_lf = lf;

    if ( fwd_dec_set.size > stats.max_size )
      stats.max_size = fwd_dec_set.size;
    // LCOV_EXCL_STOP
  }

  ht_table_clear( &fwd_dec_set, /*free_fn=*/NULL );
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
    "fds-max-load-factor = " TIDY_STAT_LF_FMT "\n", stats.max_lf
  );
  verbose_statf( vsc, "fds-max-size = %u\n", stats.max_size );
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

void fwd_dec_maybe_unneeded( CXCursor fn_csr, symbols_vtor_data const *svd ) {
  CXSourceLocation const fn_sloc = clang_getCursorLocation( fn_csr );
  if ( !clang_Location_isFromMainFile( fn_sloc ) )
    return;
  if ( !tidy_Cursor_inFileScope( fn_csr ) )
    return;

  CXCursor const canon_csr = clang_getCanonicalCursor( fn_csr );
  CXSourceLocation const canon_sloc = clang_getCursorLocation( canon_csr );
  bool const is_unneeded = !clang_equalCursors( fn_csr, canon_csr );

  if ( is_unneeded &&
       (!clang_Location_isFromMainFile( canon_sloc ) ||
        !tidy_Cursor_inFileScope( canon_csr )) ) {
    //
    // The earlier declaration is either in a header or isn't visible to
    // ordinary lookup at file scope (a block-scope or C++ friend declaration),
    // so it doesn't make this declaration redundant.
    //
    return;
  }

  assert( svd != NULL );

  bool const is_internal_linkage = !tidy_Cursor_isExternalLinkage( fn_csr );

  fwd_dec new_fwd = {
    .dec_csr = fn_csr,
    .dec_visit_id = svd->visit_id,
    .has_attributes = tidy_Cursor_hasAnyAttr( fn_csr ),
    .in_linkage_spec = tidy_Cursor_inLinkageSpec( fn_csr ),
    .is_internal_linkage = is_internal_linkage,
    .is_unneeded = is_unneeded,
    //
    // Only functions with internal linkage depends on this, so don't bother
    // looking it up for any other.
    //
    .ignore_unused =
      is_internal_linkage && cursor_is_ignored( canon_csr, TIDY_IGNORE_UNUSED )
  };

  if ( is_unneeded )
    new_fwd.def_csr = canon_csr;

  ht_table_insert( &fwd_dec_set, &new_fwd, sizeof new_fwd );
}

void fwd_dec_visit_ref( CXCursor ref_csr, symbols_vtor_data const *svd ) {
  if ( fwd_dec_set.size == 0 )
    return;                             // fast path: no candidates

  ref_csr = clang_getCanonicalCursor( ref_csr );
  fwd_dec *const fwd = fwd_dec_find( ref_csr );
  if ( fwd == NULL || fwd->first_ref_visit_id > 0 )
    return;

  assert( svd != NULL );
  fwd->first_ref_visit_id = svd->visit_id;
}

void fwd_dec_visit_def( CXCursor fn_csr, symbols_vtor_data const *svd ) {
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
  ATEXIT( &fwd_decs_cleanup );
}

unsigned fwd_decs_print_unneeded( tidy_source const *source ) {
  assert( source != NULL );

  array_t fwd_array = ARRAY_INIT( sizeof(fwd_dec) );
  array_reserve( &fwd_array, fwd_dec_set.size );

  ht_iterator_t it;
  ht_iterator_init( &it, &fwd_dec_set );
  for ( fwd_dec const *fwd; (fwd = ht_iterator_next( &it )) != NULL; ) {
    if ( !fwd_dec_is_needed( fwd ) )
      *(fwd_dec*)array_push_back( &fwd_array ) = *fwd;
  } // for

  unsigned unneeded_count = STATIC_CAST( unsigned, fwd_array.len );
  if ( unneeded_count == 0 )
    goto done;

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
  EPUTS( ": unneeded forward declarations:\n" );

  for ( size_t i = 0; i < fwd_array.len; ++i ) {
    fwd = array_at_nc( &fwd_array, i );

    CXSourceLocation const dec_sloc = clang_getCursorLocation( fwd->dec_csr );
    unsigned dec_line, dec_col;
    clang_getSpellingLocation(
      dec_sloc, /*file=*/NULL, &dec_line, &dec_col, /*offset=*/NULL
    );

    char *const fn_name = source->lang == CXLanguage_CPlusPlus ?
      tidy_Cursor_getScopedDisplayName( fwd->dec_csr ) :
      tidy_Cursor_getScopedSpelling( fwd->dec_csr );
    assert( fn_name != NULL );

    print_line_col_aligned( dec_line, dec_col );
    EPRINTF( " | \"%s\"", fn_name );
    free( fn_name );

    if ( fwd->def_visit_id == 0 || fwd->is_unneeded )
      goto next;

    bool const move_attributes = fwd->has_attributes;
    bool const move_linkage_spec =
      fwd->in_linkage_spec && !tidy_Cursor_inLinkageSpec( fwd->def_csr );

    if ( move_attributes || move_linkage_spec ) {
      CXSourceLocation const def_sloc = clang_getCursorLocation( fwd->def_csr );
      unsigned const def_line = tidy_getSpellingLocation_Line( def_sloc );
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
  fwd_decs_clear();
  return unneeded_count;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
