/*
**      symbol-tidy -- Symbol tidier
**      src/red_dec.c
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
 * Defines functions for finding and printing redundant declarations within a
 * single translation unit.
 */

// local
#include "pjl_config.h"
#include "red_dec.h"
#include "array.h"
#include "clang_util.h"
#include "color.h"
#include "fnv1a.h"
#include "hash_table.h"
#include "options.h"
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
 * @addtogroup tidy-red-dec-group
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct red_dec red_dec;

////////// structs ////////////////////////////////////////////////////////////

/**
 * A function declaration that's redundant with an earlier one in a different
 * location (usually another header).
 */
struct red_dec {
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

static void stats_print( verbose_stat_ctx* );

////////// local variables ////////////////////////////////////////////////////

/**
 * The set of redundant declarations seen by all translation units, keyed by
 * location, so each is recorded (and reported) only once.
 */
static hash_table_t red_dec_set;

////////// local functions ////////////////////////////////////////////////////

/**
 * Cleans-up all forward declarations.
 */
static void red_decs_cleanup( void ) {
  if ( IS_VERBOSE( STATISTICS ) && red_dec_set.size > 0 )
    verbose_print_statistics( &stats_print );

  ht_table_cleanup( &red_dec_set, /*free_fn=*/NULL );
}

/**
 * Compares two red_dec objects.
 *
 * @param i_rdec The first red_dec.
 * @param j_rdec The second red_dec.
 * @return Returns a number less than 0, 0, or greater than 0 if \a i_rdec is
 * less than, equal to, or greater than \a j_rdec, respectively.
 *
 * @sa red_dec_cmp_by_visit_id()
 */
NODISCARD
static int red_dec_cmp( red_dec const *i_rdec, red_dec const *j_rdec ) {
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
 * Compares two red_dec objects by \ref red_dec::dec_visit_id
 * "dec_visit_id".
 *
 * @param i_rdec The first red_dec.
 * @param j_rdec The second red_dec.
 * @return Returns a number less than 0, 0, or greater than 0 if the \ref
 * red_dec::dec_visit_id "dec_visit_id" of \a i_rdec is less than, equal
 * to, or greater than the \ref red_dec::dec_visit_id "dec_visit_id" of
 * \a j_rdec, respectively.
 *
 * @sa red_dec_cmp()
 */
NODISCARD
static int red_dec_cmp_by_visit_id( red_dec const *i_rdec,
                                    red_dec const *j_rdec ) {
  assert( i_rdec != NULL );
  assert( j_rdec != NULL );

  return (i_rdec->dec_visit_id > j_rdec->dec_visit_id) -
         (i_rdec->dec_visit_id < j_rdec->dec_visit_id);
}

/**
 * Calculates the hash of \a rdec.
 *
 * @param rdec The red_dec to calculate the hash for.
 * @return Returns said hash.
 */
NODISCARD
static ht_hash_val_t red_dec_hash( red_dec const *rdec ) {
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
  assert( vsc != NULL );

  verbose_statf( vsc, "redundant declaration set:\n" );
  verbose_statf( vsc,
    "rds-load-factor = " TIDY_STAT_LF_FMT "\n",
    ht_table_load_factor( &red_dec_set )
  );
  verbose_statf( vsc, "rds-size = %u\n", red_dec_set.size );
}
// LCOV_EXCL_STOP

////////// extern functions ///////////////////////////////////////////////////

void red_dec_maybe_add( CXCursor fn_csr, symbols_visit_data const *svd ) {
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

  red_dec new_rdec = {
    .dec_fuid = tidy_getFileUniqueID( dec_file ),
    .dec_line = dec_line,
    .dec_col = dec_col
  };
  ht_insert_rv_t const hti =
    ht_table_insert( &red_dec_set, &new_rdec, sizeof new_rdec );
  if ( !hti.inserted )
    return;

  red_dec *const rdec = HT_DINT( hti.entry );
  rdec->dec_csr = fn_csr;
  rdec->dec_file = dec_file;
  rdec->dec_visit_id = svd->visit_id;
  clang_getSpellingLocation(
    canon_loc, &rdec->canon_file, &rdec->canon_line, &rdec->canon_col,
    /*offset=*/NULL
  );
}

void red_decs_init( void ) {
  ASSERT_RUN_ONCE();
  ht_table_init(
    &red_dec_set, HT_DINT, 2.0, 64,
    POINTER_CAST( ht_cmp_fn_t, &red_dec_cmp ),
    POINTER_CAST( ht_hash_fn_t, &red_dec_hash )
  );
  ATEXIT( &red_decs_cleanup );
}

unsigned red_decs_print( tidy_source const *source ) {
  assert( source != NULL );

  array_t red_dec_array = ARRAY_INIT( sizeof(red_dec) );

  ht_iterator_t it;
  ht_iterator_init( &it, &red_dec_set );
  for ( red_dec *rdec; (rdec = ht_iterator_next( &it )) != NULL; ) {
    if ( !rdec->is_printed ) {
      *(red_dec*)array_push_back( &red_dec_array ) = *rdec;
      rdec->is_printed = true;
    }
  } // for

  unsigned const redundant_count = STATIC_CAST( unsigned, red_dec_array.len );
  if ( redundant_count == 0 )
    goto done;

  array_qsort(
    &red_dec_array,
    POINTER_CAST( array_cmp_fn_t, &red_dec_cmp_by_visit_id )
  );

  CXFile curr_file = NULL;

  for ( size_t i = 0; i < red_dec_array.len; ++i ) {
    red_dec const *const rdec = array_at_nc( &red_dec_array, i );

    if ( curr_file == NULL ||
         !clang_File_isEqual( rdec->dec_file, curr_file ) ) {
      curr_file = rdec->dec_file;
      fprint_File( stderr, curr_file );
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

    fprint_File( stderr, rdec->canon_file );
    EPUTC( ':' );
    print_line_col( rdec->canon_line, rdec->canon_col );

    EPUTS( ")\n" );
  } // for

done:
  array_cleanup( &red_dec_array, /*free_fn=*/NULL );
  return redundant_count;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
