/*
**      symbol-tidy -- Symbol tidier
**      src/cursor_util.c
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
 * Defines utility functions for libclang cursors.
 */

// local
#include "pjl_config.h"
#include "cursor_util.h"
#include "cfg.h"
#include "clang_util.h"
#include "options.h"
#include "str_util.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>

/// @endcond

/**
 * @addtogroup tidy-cursor-util-group
 * @{
 */

////////// local functions ////////////////////////////////////////////////////

/**
 * Gets whether \a sym_csr is explicitly listed as a root symbol via the
 * config. file's `root-symbols` or `root-symbols-from` keys.
 *
 * @param sym_csr The (canonical) cursor to check.
 * @param sym_name The scoped name of \a sym_csr.
 * @return Returns `true` only if \a sym_csr is explicitly listed as a root.
 *
 * @sa cursor_is_config_root()
 */
NODISCARD
static bool cursor_is_explicit_config_root( CXCursor sym_csr,
                                            char const *sym_name ) {
  CXFile const file = tidy_getCursorLocation_File( sym_csr );
  if ( file == NULL )
    return false;                       // LCOV_EXCL_LINE

  assert( sym_name != NULL );

  CXString const    path_cxs = clang_getFileName( file );
  char const *const path_cs = clang_getCString( path_cxs );
  bool const        is_root = cfg_symbol_is_root( sym_name, path_cs );

  clang_disposeString( path_cxs );
  return is_root;
}

////////// extern functions ///////////////////////////////////////////////////

bool cursor_in_ignored_class( CXCursor cursor ) {
  CXCursor scope_csr = clang_getCursorSemanticParent( cursor );

  while ( !tidy_Cursor_isInvalid( scope_csr ) ) {
    enum CXCursorKind const kind = clang_getCursorKind( scope_csr );
    if ( kind == CXCursor_TranslationUnit )
      break;

    if ( (tidy_Cursor_isClassDecl( scope_csr ) || kind == CXCursor_EnumDecl) &&
         cursor_is_ignored( scope_csr, TIDY_IGNORE_ALL ) ) {
      return true;
    }

    scope_csr = clang_getCursorSemanticParent( scope_csr );
  } // while

  return false;
}

bool cursor_is_config_root( CXCursor sym_csr, char const *sym_name ) {
  assert( sym_name != NULL );

  if ( cursor_is_explicit_config_root( sym_csr, sym_name ) )
    return true;
  if ( !tidy_Cursor_isClassFunction( sym_csr ) )
    return false;

  CXCursor const parent_csr = clang_getCursorSemanticParent( sym_csr );
  CXCursor const cls_csr = clang_getCanonicalCursor( parent_csr );
  if ( !tidy_Cursor_isClassDecl( cls_csr ) )
    return false;

  char *const cls_name = tidy_Cursor_getScopedSpelling( cls_csr );
  if ( cls_name == NULL )
    return false;                       // LCOV_EXCL_LINE
  bool const is_root = cursor_is_explicit_config_root( cls_csr, cls_name );
  free( cls_name );
  return is_root;
}

bool cursor_is_definition( CXCursor cursor ) {
  if ( tidy_Cursor_isForwardDeclarable( cursor ) ) {
    //
    // These may be forward-declared, so ask whether this cursor is the
    // definition.
    //
    return tidy_isCursorDefinition( cursor );
  }

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_EnumConstantDecl:
    case CXCursor_FieldDecl:
    case CXCursor_LabelStmt:
    case CXCursor_MacroDefinition:
    case CXCursor_TypeAliasDecl:
    case CXCursor_TypedefDecl:
      return true;

    case CXCursor_Namespace:
      return !clang_Cursor_isAnonymous( cursor );

    case CXCursor_NonTypeTemplateParameter:
    case CXCursor_TemplateTemplateParameter:
    case CXCursor_TemplateTypeParameter:
      if ( tidy_Cursor_isSpellingEqualTo( cursor, "" ) )
        return false;                   // nameless template parameter
      CXCursor const parent_csr = clang_getCursorSemanticParent( cursor );
      enum CXCursorKind parent_kind = clang_getCursorKind( parent_csr );
      switch ( parent_kind ) {
        case CXCursor_ClassTemplate:
        case CXCursor_ClassTemplatePartialSpecialization:
        case CXCursor_FunctionTemplate:
          return tidy_isCursorDefinition( parent_csr );
        default:
          return false;
      } // switch

    case CXCursor_ParmDecl:
      //
      // Only parameters of function definitions count.  Parameters of function
      // declarations and pointer-to-function types would otherwise always look
      // unused.
      //
      if ( !tidy_Cursor_inFunctionScope( cursor ) )
        return false;
      CXCursor const fn_csr = clang_getCursorSemanticParent( cursor );
      if ( !tidy_isCursorDefinition( fn_csr ) )
        return false;
      if ( tidy_Cursor_isSpellingEqualTo( cursor, "" ) )
        return false;                   // skip unnamed parameters
      return true;

    default:
      return false;
  } // switch
}

bool cursor_is_excluded( CXCursor sym_csr, char const *sym_name,
                         char const *sym_path ) {
  assert( sym_name != NULL );
  assert( sym_path != NULL );

  if ( cfg_symbol_is_ignored( TIDY_IGNORE_ALL, sym_name, sym_path ) )
    return true;

  char                   *cls_name = NULL;
  bool                    is_excluded = false;
  enum CXCursorKind const kind = clang_getCursorKind( sym_csr );
  CXCursor                parent_csr;

  switch ( kind ) {
    case CXCursor_Constructor:
      parent_csr = clang_getCursorSemanticParent( sym_csr );
      cls_name = tidy_Cursor_getScopedSpelling( parent_csr );
      if ( clang_CXXConstructor_isCopyConstructor( sym_csr ) &&
           cfg_symbol_is_ignored( TIDY_IGNORE_CXX_COPY_CTOR, cls_name,
                                  sym_path ) ) {
        is_excluded = true;
      }
      if ( clang_CXXConstructor_isMoveConstructor( sym_csr ) &&
           cfg_symbol_is_ignored( TIDY_IGNORE_CXX_MOVE_CTOR, cls_name,
                                  sym_path ) ) {
        is_excluded = true;
      }
      break;

    case CXCursor_CXXMethod:
      parent_csr = clang_getCursorSemanticParent( sym_csr );
      cls_name = tidy_Cursor_getScopedSpelling( parent_csr );
      if ( clang_CXXMethod_isCopyAssignmentOperator( sym_csr ) ) {
        if ( cfg_symbol_is_ignored( TIDY_IGNORE_CXX_COPY_ASSIGN,
                                    cls_name, sym_path ) ) {
          is_excluded = true;
        }
      }
      else if ( clang_CXXMethod_isMoveAssignmentOperator( sym_csr ) ) {
        if ( cfg_symbol_is_ignored( TIDY_IGNORE_CXX_MOVE_ASSIGN,
                                    cls_name, sym_path ) ) {
          is_excluded = true;
        }
      }
      break;

    case CXCursor_Namespace:
      //
      // Namespaces first declared in standard headers (e.g., "std") should be
      // excluded even if re-opened in user code.
      //
      sym_csr = clang_getCanonicalCursor( sym_csr );
      is_excluded = tidy_Cursor_isInSystemHeader( sym_csr );
      break;

    default:
      /* suppress warning */;
  } // switch

  free( cls_name );
  return is_excluded;
}

bool cursor_is_ignored( CXCursor cursor, tidy_ignore ignore ) {
  cursor = clang_getCanonicalCursor( cursor );
  CXFile const file = tidy_getCursorLocation_File( cursor );
  if ( unlikely( file == NULL ) )
    return false;                       // LCOV_EXCL_LINE

  char *const name = tidy_Cursor_getScopedSpelling( cursor );
  bool is_ignored = false;
  if ( !null_or_empty( name ) ) {
    CXString const    path_cxs = clang_getFileName( file );
    char const *const path_cs = clang_getCString( path_cxs );
    is_ignored = cfg_symbol_is_ignored( ignore, name, path_cs );
    clang_disposeString( path_cxs );
  }

  free( name );
  return is_ignored;
}

bool cursor_is_maybe_int_link( CXCursor sym_csr ) {
  enum CXCursorKind const kind = clang_getCursorKind( sym_csr );
  switch ( kind ) {
    case CXCursor_FunctionDecl:
    case CXCursor_VarDecl:
      break;
    default:
      return false;
  } // switch

  if ( !tidy_Cursor_isExternalLinkage( sym_csr ) )
    return false;                       // already static

  CXCursor const parent_csr = clang_getCursorSemanticParent( sym_csr );
  if ( tidy_Cursor_isClassDecl( parent_csr ) )
    return false;                       // static data member

  CXCursor const tmpl_csr = clang_getSpecializedCursorTemplate( sym_csr );
  if ( !tidy_Cursor_isInvalid( tmpl_csr ) ) {
    //
    // If it's not invalid, it means it's a function template specialization
    // which means it can't be static.
    //
    return false;
  }

  return true;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
