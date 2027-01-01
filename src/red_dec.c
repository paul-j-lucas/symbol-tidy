/*
**      symbol-tidy -- Symbol tidier
**      src/red_dec.c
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

typedef struct rd_red_decs_print  rd_red_decs_print;
typedef struct red_dec            red_dec;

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

  /**
   * Additional members needed only by red_decs_print().
   *
   * @remarks `CXCursor` and `CXFile` objects are relative to their translation
   * unit, so, after we've moved on to the next one, if any, they become
   * invalid and are marked as such by setting \ref is_printed to `true`.
   */
  struct rd_red_decs_print {
    CXCursor      dec_csr;              ///< The redundant declaration.
    CXFile        dec_file;             ///< The declaration's file.

    /**
     * @anchor rd_red_decs_print_dec_visit_id
     * @copydoc symbols_vtor_data::visit_id
     */
    unsigned      dec_visit_id;

    CXFile        canon_file;           ///< First declaration's file.
    unsigned      canon_line;           ///< First declaration's line.
    unsigned      canon_col;            ///< First declaration's column.
  } rdp;                                ///< Members for red_decs_print().
};

////////// local functions ////////////////////////////////////////////////////

static void stats_print( verbose_stat_ctx* );

////////// local variables ////////////////////////////////////////////////////

/**
 * The set of redundant declarations seen by all translation units, keyed by
 * location, so each is recorded (and reported) only once.
 *
 * @note Entries are \ref red_dec objects stored internally.
 */
static hash_table_t red_dec_set;

////////// local functions ////////////////////////////////////////////////////

/**
 * Cleans-up all redundant declarations.
 */
static void red_decs_cleanup( void ) {
  // LCOV_EXCL_START
  if ( IS_VERBOSE( STATISTICS ) && red_dec_set.size > 0 )
    verbose_print_statistics( &stats_print );
  // LCOV_EXCL_STOP

  ht_table_cleanup( &red_dec_set, /*free_fn=*/NULL );
}

// LCOV_EXCL_START: used only if there's a collision in the hash table.
/**
 * Compares two red_dec objects.
 *
 * @param i_rd The first red_dec.
 * @param j_rd The second red_dec.
 * @return Returns a number less than 0, 0, or greater than 0 if \a i_rd is
 * less than, equal to, or greater than \a j_rd, respectively.
 *
 * @sa red_dec_cmp_by_dec_visit_id()
 */
NODISCARD
static int red_dec_cmp( red_dec const *i_rd, red_dec const *j_rd ) {
  int cmp = tidy_FileUniqueID_cmp( &i_rd->dec_fuid, &j_rd->dec_fuid );
  if ( cmp != 0 )
    return cmp;
  cmp = CMP_3WAY( i_rd->dec_line, j_rd->dec_line );
  return cmp != 0 ? cmp : CMP_3WAY( i_rd->dec_col, j_rd->dec_col );
}
// LCOV_EXCL_STOP

/**
 * Compares two red_dec objects by \ref rd_red_decs_print_dec_visit_id
 * "dec_visit_id".
 *
 * @param i_rd The first red_dec.
 * @param j_rd The second red_dec.
 * @return Returns a number less than 0, 0, or greater than 0 if the \ref
 * rd_red_decs_print_dec_visit_id "dec_visit_id" of \a i_rd is less than, equal
 * to, or greater than that of \a j_rd, respectively.
 *
 * @sa red_dec_cmp()
 */
NODISCARD
static int red_dec_cmp_by_dec_visit_id( red_dec const *i_rd,
                                        red_dec const *j_rd ) {
  return CMP_3WAY( i_rd->rdp.dec_visit_id, j_rd->rdp.dec_visit_id );
}

/**
 * Calculates the hash of \a rd.
 *
 * @param rd The red_dec to calculate the hash for.
 * @return Returns said hash.
 */
NODISCARD
static ht_hash_val_t red_dec_hash( red_dec const *rd ) {
  fnv1a_t hash = tidy_FileUniqueID_hash( &rd->dec_fuid );
  hash = fnv1a64_mem( hash, &rd->dec_line, sizeof rd->dec_line );
  hash = fnv1a64_mem( hash, &rd->dec_col , sizeof rd->dec_col  );
  return STATIC_CAST( ht_hash_val_t, hash );
}

// LCOV_EXCL_START
/**
 * Prints statistics for redundant declarations.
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

void red_dec_maybe_add( CXCursor fn_csr, symbols_vtor_data const *svd ) {
  assert( svd != NULL );

  CXCursor const canon_csr = clang_getCanonicalCursor( fn_csr );
  if ( clang_equalCursors( fn_csr, canon_csr ) )
    return;                             // the first declaration
  if ( !tidy_Cursor_inFileScope( canon_csr ) )
    return;                             // block-scope or friend declaration

  CXSourceLocation const dec_sloc = clang_getCursorLocation( fn_csr );
  CXSourceLocation const canon_sloc = clang_getCursorLocation( canon_csr );

  if ( clang_Location_isInSystemHeader( dec_sloc ) ||
       clang_Location_isInSystemHeader( canon_sloc ) ) {
    return;                             // LCOV_EXCL_LINE
  }
  if ( clang_Location_isFromMainFile( canon_sloc ) )
    return;                             // fwd_dec_maybe_unneeded() handles it
  if ( !tidy_Cursor_inFileScope( fn_csr ) || tidy_Cursor_inMacro( fn_csr ) )
    return;
  if ( tidy_Cursor_hasAnyAttr( fn_csr ) )
    return;                             // the redeclaration adds something
  if ( tidy_Cursor_redeclarationAffectsInline( fn_csr, canon_csr ) )
    return;                             // e.g., extern inline
  if ( tidy_spellingLocation_isEqual( dec_sloc, canon_sloc ) )
    return;                             // same header included twice

  CXFile    dec_file;
  unsigned  dec_line, dec_col;
  clang_getSpellingLocation(
    dec_sloc, &dec_file, &dec_line, &dec_col, /*offset=*/NULL
  );

  red_dec new_rd = {
    .dec_fuid = tidy_getFileUniqueID( dec_file ),
    .dec_line = dec_line,
    .dec_col = dec_col
  };
  ht_insert_rv_t const hti =
    ht_table_insert( &red_dec_set, &new_rd, sizeof new_rd );
  if ( hti.inserted ) {
    red_dec *const rd = HT_DINT( hti.entry );
    rd->rdp.dec_csr = fn_csr;
    rd->rdp.dec_file = dec_file;
    rd->rdp.dec_visit_id = svd->visit_id;
    clang_getSpellingLocation(
      canon_sloc, &rd->rdp.canon_file, &rd->rdp.canon_line, &rd->rdp.canon_col,
      /*offset=*/NULL
    );
  }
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
  for ( red_dec *rd; (rd = ht_iterator_next( &it )) != NULL; ) {
    if ( !rd->is_printed ) {
      *(red_dec*)array_push_back( &red_dec_array ) = *rd;
#ifndef NDEBUG
      rd->rdp = (rd_red_decs_print){ 0 };
#endif /* NDEBUG */
      rd->is_printed = true;
    }
  } // for

  unsigned const redundant_count = STATIC_CAST( unsigned, red_dec_array.len );
  if ( redundant_count == 0 )
    goto done;

  array_qsort(
    &red_dec_array,
    POINTER_CAST( array_cmp_fn_t, &red_dec_cmp_by_dec_visit_id )
  );

  CXFile curr_file = NULL;

  for ( size_t i = 0; i < red_dec_array.len; ++i ) {
    red_dec const *const rd = array_at_nc( &red_dec_array, i );

    if ( curr_file == NULL ||
         !clang_File_isEqual( rd->rdp.dec_file, curr_file ) ) {
      curr_file = rd->rdp.dec_file;
      fprint_File( stderr, curr_file );
      EPUTS( ": " );
      color_start( stderr, sgr_warning );
      EPUTS( "warning" );
      color_end( stderr, sgr_warning );
      EPUTS( ": redundant declarations:\n" );
    }

    print_line_col_aligned( rd->dec_line, rd->dec_col );

    char *const fn_name = source->lang == CXLanguage_CPlusPlus ?
      tidy_Cursor_getScopedDisplayName( rd->rdp.dec_csr ) :
      tidy_Cursor_getScopedSpelling( rd->rdp.dec_csr );
    assert( fn_name != NULL );
    EPRINTF( " | \"%s\" (also declared at ", fn_name );
    free( fn_name );

    fprint_File( stderr, rd->rdp.canon_file );
    EPUTC( ':' );
    print_line_col( rd->rdp.canon_line, rd->rdp.canon_col );

    EPUTS( ")\n" );
  } // for

done:
  array_cleanup( &red_dec_array, /*free_fn=*/NULL );
  return redundant_count;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
