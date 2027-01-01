/*
**      symbol-tidy -- Symbol tidier
**      src/cxx_adl.c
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
 * Defined functions for dealing with C++ argument-dependent lookup (ADL).
 */

// local
#include "pjl_config.h"
#include "cxx_util.h"
#include "clang_util.h"
#include "fnv1a.h"
#include "hash_table.h"
#include "options.h"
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
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/// @endcond

/**
 * @addtogroup tidy-cxx-adl-group
 * @{
 */

////////// local functions ////////////////////////////////////////////////////

static void stats_print( verbose_stat_ctx* );

////////// extern variables ///////////////////////////////////////////////////

/// @cond DOXYGEN_IGNORE
/// Otherwise Doxygen generates two entries.

hash_table_t cxx_adl_name_set;

/// @endcond

////////// local variables ////////////////////////////////////////////////////

/**
 * Set of USRs (Unified Symbol Resolutions) of user-defined classes and
 * enumerations that appear, at any depth, as template arguments of types seen
 * in user code.
 *
 * @remarks These are the classes that can make a user's function visible to
 * ADL from within an instantiation of a standard template.
 *
 * @note Entries are strings stored internally.
 */
static hash_table_t cxx_adl_type_set;

////////// local functions ////////////////////////////////////////////////////

/**
 * Cleans-up all C++ ADL data.
 */
static void cxx_adl_cleanup( void ) {
  // LCOV_EXCL_START
  if ( IS_VERBOSE( STATISTICS ) &&
       (cxx_adl_name_set.size > 0 || cxx_adl_type_set.size > 0) ) {
    verbose_print_statistics( &stats_print );
  }
  // LCOV_EXCL_STOP

  ht_table_cleanup( &cxx_adl_name_set, /*free_fn=*/NULL );
  ht_table_cleanup( &cxx_adl_type_set, /*free_fn=*/NULL );
}

// LCOV_EXCL_START
/**
 * Prints statistics for C++ ADL hash tables if requested.
 *
 * @param vsc The verbose_stat_ctx to use.
 */
static void stats_print( verbose_stat_ctx *vsc ) {
  verbose_statf( vsc, "adl-name set:\n" );
  verbose_statf( vsc,
    "adl-ns-load-factor = " TIDY_STAT_LF_FMT "\n",
    ht_table_load_factor( &cxx_adl_name_set )
  );
  verbose_statf( vsc, "adl-ns-size = %u\n", cxx_adl_name_set.size );

  verbose_statf( vsc, "adl-type set:\n" );
  verbose_statf( vsc,
    "adl-ts-load-factor = " TIDY_STAT_LF_FMT "\n",
    ht_table_load_factor( &cxx_adl_type_set )
  );
  verbose_statf( vsc, "adl-ts-size = %u\n", cxx_adl_type_set.size );
}
// LCOV_EXCL_STOP

/**
 * Initializes \a set for holding strings internally.
 *
 * @param set The set to initialize.
 */
static void str_set_init( hash_table_t *set ) {
  assert( set != NULL );
  ht_table_init(
    set, HT_DINT, 2.0, 256,
    POINTER_CAST( ht_cmp_fn_t, &strcmp ),
    POINTER_CAST( ht_hash_fn_t, &fnv1a_str )
  );
}

////////// extern functions ///////////////////////////////////////////////////

void cxx_adl_collect_classes( CXType type, bool skip_top, hash_table_t *set ) {
  assert( set != NULL );

  type = clang_getCanonicalType( type );
  for (;;) {
    CXType inner = clang_getPointeeType( type );
    if ( inner.kind == CXType_Invalid )
      inner = clang_getArrayElementType( type );
    if ( inner.kind == CXType_Invalid )
      break;
    inner = clang_getCanonicalType( inner );
    if ( clang_equalTypes( inner, type ) )
      break;                            // dependent "auto" is its own pointee
    type = inner;
  } // for

  if ( type.kind == CXType_Invalid )
    return;

  if ( !skip_top ) {
    CXCursor decl_csr = clang_getTypeDeclaration( type );
    enum CXCursorKind kind = clang_getCursorKind( decl_csr );
    if ( kind == CXCursor_EnumDecl || tidy_Cursor_isClassDecl( decl_csr ) ) {
      //
      // Use the primary template, if any, so that vec<int> and vec<T> have the
      // same key.
      //
      CXCursor const tmpl_csr = clang_getSpecializedCursorTemplate( decl_csr );
      if ( !clang_Cursor_isNull( tmpl_csr ) )
        decl_csr = tmpl_csr;

      if ( !tidy_Cursor_isInSystemHeader( decl_csr ) ) {
        char *const usr = tidy_getCursorUSR( decl_csr );
        if ( usr != NULL ) {
          if ( set->buckets == NULL )
            str_set_init( set );
          ht_table_insert( set, usr, strlen( usr ) + 1/*'\0'*/ );
          free( usr );
        }
      }
    }
  }

  int const num_args = clang_Type_getNumTemplateArguments( type );
  for ( int i = 0; i < num_args; ++i ) {
    CXType const arg_type =
      clang_Type_getTemplateArgumentAsType( type, (unsigned)i );
    cxx_adl_collect_classes( arg_type, /*skip_top=*/false, set );
  } // for
}

void cxx_adl_mark_roots( void ) {
  ASSERT_RUN_ONCE();

  if ( cxx_adl_name_set.size == 0 || cxx_adl_type_set.size == 0 )
    return;

  ht_iterator_t sym_it;
  ht_iterator_init( &sym_it, &tidy_symbol_set );
  for ( tidy_symbol *sym; (sym = ht_iterator_next( &sym_it )) != NULL; ) {
    if ( sym->is_root || sym->cxx_adl_usr_set.size == 0 )
      continue;

    char const *const unqual_name = cxx_unqual_name( sym->name );
    ht_entry_t const *entry = ht_table_find( &cxx_adl_name_set, unqual_name );
    if ( entry == NULL )
      continue;

    ht_iterator_t usr_it;
    ht_iterator_init( &usr_it, &sym->cxx_adl_usr_set );
    for ( char const *usr; (usr = ht_iterator_next( &usr_it )) != NULL; ) {
      entry = ht_table_find( &cxx_adl_type_set, usr );
      if ( entry != NULL ) {
        sym->is_root = true;
        break;
      }
    } // for
  } // for
}

void cxx_adl_name_set_add( char const *name ) {
  ht_table_insert(
    &cxx_adl_name_set, CONST_CAST( char*, name ), strlen( name ) + 1/*'\0'*/
  );
}

void cxx_adl_type_set_add( CXType type ) {
  type = clang_getCanonicalType( type );
  if ( type.kind == CXType_FunctionProto ) {
    CXType const res_type = clang_getResultType( type );
    cxx_adl_collect_classes( res_type, /*skip_top=*/true, &cxx_adl_type_set );
    int const num_args = clang_getNumArgTypes( type );
    for ( int i = 0; i < num_args; ++i ) {
      CXType const arg_type = clang_getArgType( type, (unsigned)i );
      cxx_adl_collect_classes( arg_type, /*skip_top=*/true, &cxx_adl_type_set );
    } // for
  }
  else {
    cxx_adl_collect_classes( type, /*skip_top=*/true, &cxx_adl_type_set );
  }
}

void cxx_adl_init( void ) {
  ASSERT_RUN_ONCE();
  str_set_init( &cxx_adl_name_set );
  str_set_init( &cxx_adl_type_set );
  ATEXIT( &cxx_adl_cleanup );
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
