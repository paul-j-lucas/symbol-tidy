/*
**      symbol-tidy -- Symbol tidier
**      src/clang_util.c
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
 * Defines utility functions for libclang.
 */

// local
#include "pjl_config.h"
#include "clang_util.h"
#include "array.h"
#include "fnv1a.h"
#include "path_util.h"
#include "str_util.h"
#include "strbuf.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <ctype.h>
#include <stdbool.h>
#include <string.h>

/// @endcond

/**
 * @addtogroup clang-util-group
 * @{
 */

////////// macros /////////////////////////////////////////////////////////////

/**
 * The number of tokens to get when tokenizing for an attribute.
 *
 * @remarks
 * @parblock
 * To get the tokens for a cursor, you'd ordinarily use the range from
 * `clang_getCursorExtent()`.
 *
 * However, for an attribute, if it's is inside a macro, libclang puts the end
 * of the range at the end of the macro's expansion, so the range can span two
 * files and you can't tokenize across file boundaries.
 *
 * Instead, use a range starting at the attribute's own location and ending
 * some reasonable size away and tokenize that.
 * @endparblock
 *
 * @sa hasMaybeUnusedAttr_vtor()
 */
#define ATTR_TOKENIZE_WINDOW_SIZE 64

////////// typedefs ///////////////////////////////////////////////////////////

#ifdef HAVE_TYPEOF
typedef typeof( ((CXFileUniqueID*)0)->data[0] ) CXFileUniqueID_data_t;
#else
typedef unsigned long long CXFileUniqueID_data_t;
#endif /* HAVE_TYPEOF */

typedef struct callsBaseConstructor_data    callsBaseConstructor_data;
typedef struct getCursorByName_data         getCursorByName_data;
typedef CXString                          (*getCursorName_fn)( CXCursor );
typedef CXCursor                          (*getCursorParent_fn)( CXCursor );
typedef struct getFieldInitializer_data     getFieldInitializer_data;
typedef struct getFunctionParamIndex_data   getFunctionParamIndex_data;
typedef struct getInheritedConstructor_data getInheritedConstructor_data;
typedef struct getPrimaryTemplateParam_data getPrimaryTemplateParam_data;
typedef struct getTemplateParamIndex_data   getTemplateParamIndex_data;

////////// structs ////////////////////////////////////////////////////////////

/**
 * Additional data passed to callsBaseConstructor_vtor().
 */
struct callsBaseConstructor_data {
  CXCursor  find_base_cls_csr;          ///< The base class cursor to find.
  bool      explicitly_calls_base_ctor; ///< Explicitly calls base constructor?
};

/**
 * Additional data passed to getCursorByName_vtor().
 */
struct getCursorByName_data {
  char const *find_name;                ///< The name to find.
  CXCursor    found_csr;                ///< The name's cursor, if found.
  CXCursor    skip_csr;                 ///< Skip this cursor.
  bool        cxx_recurse_into_scope;   ///< C++: recurse into scope?
};

/**
 * Additional data passed by getFieldInitializer_vtor() and
 * getFieldMemInitializer_vtor().
 */
struct getFieldInitializer_data {
  CXCursor  field_csr;                  ///< The field to look for.
  CXCursor  init_csr;                   ///< What initialized it, if anything.
};

/**
 * Additional data passed to getFunctionParamIndex_vtor().
 */
struct getFunctionParamIndex_data {
  CXCursor  find_param_csr;             ///< The parameter to find.
  unsigned  param_idx;                  ///< Its index, once found.
};

/**
 * Additional data passed to getInheritedConstructor_vtor().
 */
struct getInheritedConstructor_data {
  CXSourceLocation  ctor_sloc;          ///< Location of the inherited ctor.
  CXCursor          using_csr;          ///< The using declaration, if found.
};

/**
 * Additional data passed to getPrimaryTemplateParam_vtor()
 */
struct getPrimaryTemplateParam_data {
  array_t tmpl_param_csrs;              ///< The template parameter cursors.
  bool    orphans_only;                 ///< Do we want orphans only?
};

/**
 * Additional data passed to getTemplateParamIndex_vtor().
 */
struct getTemplateParamIndex_data {
  unsigned  find_idx;                   ///< Index of parameter to find.
  unsigned  curr_idx;                   ///< Current index.
  CXCursor  found_csr;                  ///< Found template type cursor.
};

////////// local functions ////////////////////////////////////////////////////

NODISCARD
static bool     tidy_Cursor_isScopeDecl( CXCursor ),
                tidy_Cursor_isUnscopedEnumConstantDecl( CXCursor );

NODISCARD
static CXCursor tidy_getCursorDefinition( CXCursor );

////////// local functions ////////////////////////////////////////////////////

/**
 * A helper function for tidy_Cursor_callsBaseConstructor() that looks for an
 * explicit base class constructor call.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data The getCursorByName_data to use.
 * @return Returns either `CXChildVisit_Break` or `CXChildVisit_Continue`.
 */
static enum CXChildVisitResult callsBaseConstructor_vtor( CXCursor cursor,
                                                          CXCursor vtor_par_csr,
                                                          CXClientData data ) {
  (void)vtor_par_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_CallExpr )
    goto skip;

  CXCursor const ref_csr = clang_getCursorReferenced( cursor );
  if ( unlikely( tidy_Cursor_isInvalid( ref_csr ) ) )
    goto skip;                          // LCOV_EXCL_LINE

  enum CXCursorKind const ref_kind = clang_getCursorKind( ref_csr );
  if ( ref_kind != CXCursor_Constructor )
    goto skip;                          // LCOV_EXCL_LINE

  CXCursor sem_par_csr = clang_getCursorSemanticParent( ref_csr );
  sem_par_csr = clang_getCanonicalCursor( sem_par_csr );

  assert( data != NULL );
  callsBaseConstructor_data *const cbcd = data;
  if ( clang_equalCursors( sem_par_csr, cbcd->find_base_cls_csr ) ) {
    cbcd->explicitly_calls_base_ctor = true;
    return CXChildVisit_Break;
  }

skip:
  return CXChildVisit_Continue;
}

/**
 * A helper function for tidy_Cursor_getConstructorInfo().
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data A pointer to receive that the class has a constuctor.
 * @return Always returns `CXChildVisit_Continue`.
 */
static enum CXChildVisitResult getConstructorInfo_vtor( CXCursor cursor,
                                                        CXCursor vtor_par_csr,
                                                        CXClientData data ) {
  (void)vtor_par_csr;
  assert( data != NULL );
  tidy_ConstructorInfo *const ctor_info = data;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_CXXBaseSpecifier:;
      CXCursor base_cls_csr = tidy_Cursor_getBaseSpecifierClass( cursor );
      if ( tidy_Cursor_isInvalid( base_cls_csr ) ) {
        CXType const type = clang_getCursorType( cursor );
        base_cls_csr = clang_getTypeDeclaration( type );
      }
      if ( unlikely( tidy_Cursor_isInvalid( base_cls_csr ) ) )
        break;                          // LCOV_EXCL_LINE
      if ( !tidy_Cursor_getConstructorInfo( base_cls_csr, ctor_info ) )
        break;
      FALLTHROUGH;

    case CXCursor_Constructor:
      if ( clang_CXXConstructor_isDefaultConstructor( cursor ) ) {
        if ( clang_Cursor_isNull( ctor_info->def_ctor_csr ) )
          ctor_info->def_ctor_csr = cursor;
      }
      else if ( !clang_CXXConstructor_isCopyConstructor( cursor ) &&
                !clang_CXXConstructor_isMoveConstructor( cursor ) ) {
        ctor_info->has_other_ctors = true;
      }
      break;

    default:
      /* suppress warning */;
  } // switch

  return CXChildVisit_Continue;
}

/**
 * A helper function for tidy_getCursorByName() that visits each symbol within
 * a scope attempting to find one having \ref getCursorByName_data::find_name
 * "find_name".
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data The getCursorByName_data to use.
 * @return Returns `CXChildVisit_Break` only if found or
 * `CXChildVisit_Continue` or `CXChildVisit_Recurse` otherwise.
 */
static enum CXChildVisitResult getCursorByName_vtor( CXCursor cursor,
                                                     CXCursor vtor_par_csr,
                                                     CXClientData data ) {
  (void)vtor_par_csr;
  assert( data != NULL );

  getCursorByName_data *const gcbnd = data;

  if ( clang_equalCursors( cursor, gcbnd->skip_csr ) )
    goto skip;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_CXXBaseSpecifier:;
      CXCursor base_cls_csr = tidy_Cursor_getBaseSpecifierClass( cursor );
      if ( tidy_Cursor_isInvalid( base_cls_csr ) ) {
        CXType const type = clang_getCursorType( cursor );
        base_cls_csr = clang_getTypeDeclaration( type );
      }
      if ( !tidy_Cursor_isInvalid( base_cls_csr ) ) {
        CXCursor const cls_def_csr = tidy_getCursorDefinition( base_cls_csr );
        clang_visitChildren( cls_def_csr, &getCursorByName_vtor, data );
      }
      break;

    default:
      if ( !clang_isDeclaration( kind ) )
        break;
      FALLTHROUGH;

    case CXCursor_LabelStmt:
    case CXCursor_MacroDefinition:
    case CXCursor_Namespace:
      if ( tidy_Cursor_isSpellingEqualTo( cursor, gcbnd->find_name ) ) {
        gcbnd->found_csr = cursor;
        return CXChildVisit_Break;
      }
      if ( kind == CXCursor_Namespace && gcbnd->cxx_recurse_into_scope )
        return CXChildVisit_Recurse;
      break;
  } // switch

skip:
  return CXChildVisit_Continue;
}

/**
 * A helper function for tidy_Cursor_getDefaultConstructor() that visits each
 * symbol attempting to find a default constructor.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data A pointer to receive the cursor for the default constructor.
 * @return Returns either `CXChildVisit_Break` or `CXChildVisit_Recurse`.
 */
static
enum CXChildVisitResult getDefaultConstructor_vtor( CXCursor cursor,
                                                    CXCursor vtor_par_csr,
                                                    CXClientData data ) {
  (void)vtor_par_csr;

  if ( clang_CXXConstructor_isDefaultConstructor( cursor ) ) {
    assert( data != NULL );
    CXCursor *const def_ctor_csr = data;
    *def_ctor_csr = cursor;
    return CXChildVisit_Break;
  }

  return CXChildVisit_Continue;
}

/**
 * A helper function for tidy_Cursor_getDestructor() that visits each symbol
 * attempting to find a destructor.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data A pointer to receive the cursor for the default constructor.
 * @return Returns `CXChildVisit_Break` only if found or
 * `CXChildVisit_Continue` if not.
 */
static enum CXChildVisitResult getDestructor_vtor( CXCursor cursor,
                                                   CXCursor vtor_par_csr,
                                                   CXClientData data ) {
  (void)vtor_par_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind == CXCursor_Destructor ) {
    assert( data != NULL );
    CXCursor *const dtor_csr = data;
    *dtor_csr = cursor;
    return CXChildVisit_Break;
  }

  return CXChildVisit_Continue;
}

/**
 * A helper function for tidy_Cursor_getFirstExprChild() that visits only the
 * first expression child cursor, if any, of a cursor.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data A pointer to receive the first expression child cursor.
 * @return Returns `CXChildVisit_Break` only if \a cursor is an expression or
 * `CXChildVisit_Continue` otherwise.
 *
 * @sa getFirstChild_vtor()
 */
static enum CXChildVisitResult getFirstExprChild_vtor( CXCursor cursor,
                                                       CXCursor vtor_par_csr,
                                                       CXClientData data ) {
  (void)vtor_par_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( clang_isExpression( kind ) ) {
    assert( data != NULL );
    CXCursor *const expr_csr = data;
    *expr_csr = cursor;
    return CXChildVisit_Break;
  }
  return CXChildVisit_Continue;
}

/**
 * Helper function for tidy_Cursor_getFunctionParamIndex() that finds the zero-
 * based index of a parameter among a function template's parameters.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The parent cursor of \a cursor.
 * @param data A pointer to the getFunctionParamIndex_data to use.
 * @return Returns `CXChildVisit_Break` only if the parameter is found;
 * `CXChildVisit_Continue` otherwise.
 */
static
enum CXChildVisitResult getFunctionParamIndex_vtor( CXCursor cursor,
                                                    CXCursor vtor_par_csr,
                                                    CXClientData data ) {
  (void)vtor_par_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_ParmDecl )
    goto skip;
  CXCursor const sem_par_csr = clang_getCursorSemanticParent( cursor );
  if ( !clang_equalCursors( sem_par_csr, vtor_par_csr ) )
    goto skip;

  assert( data != NULL );
  getFunctionParamIndex_data *const gpid = data;
  if ( clang_equalCursors( cursor, gpid->find_param_csr ) )
    return CXChildVisit_Break;
  ++gpid->param_idx;

skip:
  return CXChildVisit_Continue;
}

/**
 * Given a cursor at a local name of an enumeration, class, class data member,
 * class member function, structure, union, or namespace, gets the fully scoped
 * name skipping inline namespaces.
 *
 * @param cursor The cursor at a symbol.
 * @param name_fn The libclang function to use to get the name of \a cursor.
 * @param sbuf The strbuf to use.
 */
static void getScopedName_impl( CXCursor cursor, getCursorName_fn name_fn,
                                strbuf_t *sbuf ) {
  assert( name_fn != NULL );
  assert( sbuf != NULL );

  CXCursor sem_par_csr = clang_getCursorSemanticParent( cursor );

  if ( tidy_Cursor_isUnscopedEnumConstantDecl( cursor ) )
    sem_par_csr = clang_getCursorSemanticParent( sem_par_csr );

  while ( clang_Cursor_isInlineNamespace( sem_par_csr ) )
    sem_par_csr = clang_getCursorSemanticParent( sem_par_csr );

  if ( tidy_Cursor_isScopeDecl( sem_par_csr ) )
    getScopedName_impl( sem_par_csr, name_fn, sbuf );

  CXString const name_cxs = (*name_fn)( cursor );
  char const *const name = null_if_empty( clang_getCString( name_cxs ) );
  if ( name == NULL || name[0] == '(' )
    goto done;  // Skip "(anonymous ...)" and "(unnamed ...)".

  if ( sbuf->len > 0 )
    strbuf_putsn( sbuf, "::", STRLITLEN( "::" ) );
  strbuf_puts( sbuf, name );

done:
  clang_disposeString( name_cxs );
}

/**
 * Helper function for both tidy_Cursor_getScopedDisplayName() and
 * tidy_Cursor_getScopedSpelling().
 *
 * @param cursor The cursor at a symbol.
 * @param name_fn The libclang function to use to get the name of \a cursor.
 * @return Returns the fully scoped name.  The caller is responsible for
 * freeing it.
 */
static char* getScopedName_thunk( CXCursor cursor, getCursorName_fn name_fn ) {
  assert( name_fn != NULL );

  CXCursor const ref_csr = clang_getCursorReferenced( cursor );
  if ( !tidy_Cursor_isInvalid( ref_csr ) )
    cursor = ref_csr;

  strbuf_t sbuf = STRBUF_INIT();
  getScopedName_impl( cursor, name_fn, &sbuf );
  return strbuf_take( &sbuf );
}

/**
 * A helper function for getFieldInitializer_vtor() that looks to see whether a
 * field is mem-initialized by a constructor.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The parent of \a cursor.
 * @param data The getFieldInitializer_data to use.
 * @return Returns either `CXChildVisit_Break` or `CXChildVisit_Continue`.
 */
static
enum CXChildVisitResult getFieldMemInitializer_vtor( CXCursor cursor,
                                                     CXCursor vtor_par_csr,
                                                     CXClientData data ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_MemberRef )
    goto skip;

  assert( data != NULL );
  getFieldInitializer_data *const gfid = data;

  CXCursor const ref_csr = clang_getCursorReferenced( cursor );
  if ( clang_equalCursors( ref_csr, gfid->field_csr ) ) {
    gfid->init_csr = vtor_par_csr;
    return CXChildVisit_Break;
  }

skip:
  return CXChildVisit_Recurse;
}

/**
 * A helper function for tidy_Cursor_getFieldInitializer() that looks for a
 * construcor that mem-initializes a given field.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data The getFieldInitializer_data to use.
 * @return Returns either `CXChildVisit_Break` or `CXChildVisit_Continue`.
 */
static enum CXChildVisitResult getFieldInitializer_vtor( CXCursor cursor,
                                                         CXCursor vtor_par_csr,
                                                         CXClientData data ) {
  (void)vtor_par_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_Constructor )
    goto skip;

  assert( data != NULL );
  getFieldInitializer_data *const gfid = data;
  if ( clang_visitChildren( cursor, &getFieldMemInitializer_vtor, gfid ) )
    return CXChildVisit_Break;

skip:
  return CXChildVisit_Continue;
}

/**
 * A helper function for tidy_Cursor_getInheritedConstructor() that finds the
 * using declaration that declared an inherited constructor.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data The getInheritedConstructor_data to use.
 * @return Returns `CXChildVisit_Break` only if the using declaration is found;
 * otherwise returns `CXChildVisit_Continue`.
 */
static
enum CXChildVisitResult getInheritedConstructor_vtor( CXCursor cursor,
                                                      CXCursor vtor_par_csr,
                                                      CXClientData data ) {
  (void)vtor_par_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_UsingDeclaration )
    goto skip;

  assert( data != NULL );
  getInheritedConstructor_data *const gicd = data;

  CXSourceLocation const sloc = clang_getCursorLocation( cursor );
  if ( clang_equalLocations( sloc, gicd->ctor_sloc ) ) {
    gicd->using_csr = cursor;
    return CXChildVisit_Break;
  }

skip:
  return CXChildVisit_Continue;
}

/**
 * A helper function for tidy_Cursor_getPrimaryTemplateParam() that collects
 * template parameters into an array.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data The getPrimaryTemplateParam_data to use.
 * @return Always returns `CXChildVisit_Continue`.
 */
static
enum CXChildVisitResult getPrimaryTemplateParam_vtor( CXCursor cursor,
                                                      CXCursor vtor_par_csr,
                                                      CXClientData data ) {
  (void)vtor_par_csr;
  assert( data != NULL );
  getPrimaryTemplateParam_data *const gptpd = data;

  bool const is_tmpl_param = gptpd->orphans_only ?
    tidy_Cursor_isOrphanTemplateParam( cursor ) :
    tidy_Cursor_isTemplateParam( cursor );

  if ( is_tmpl_param )
    *(CXCursor*)array_push_back( &gptpd->tmpl_param_csrs ) = cursor;

  return CXChildVisit_Continue;
}

/**
 * A helper function for tidy_Cursor_getTemplateParamIndex() that visits a
 * template's direct children looking for its i-th template parameter.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data The getTemplateParamIndex_data to use.
 * @return Returns `CXChildVisit_Break` or `CXChildVisit_Continue`.
 */
static
enum CXChildVisitResult getTemplateParamIndex_vtor( CXCursor cursor,
                                                    CXCursor vtor_par_csr,
                                                    CXClientData data ) {
  (void)vtor_par_csr;

  enum CXCursorKind kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_NonTypeTemplateParameter:
    case CXCursor_TemplateTemplateParameter:
    case CXCursor_TemplateTypeParameter:;
      getTemplateParamIndex_data *const gtpid = data;
      if ( gtpid->curr_idx == gtpid->find_idx ) {
        if ( kind == CXCursor_TemplateTypeParameter )
          gtpid->found_csr = cursor;
        return CXChildVisit_Break;
      }
      ++gtpid->curr_idx;
      break;
    default:
      /* suppress warning */;
  } // switch

  return CXChildVisit_Continue;
}

/**
 * A helper function for tidy_Cursor_hasAnyAttr() that breaks on the first
 * attribute.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data Not used.
 * @return Returns `CXChildVisit_Break` only if \a cursor is an attribute;
 * otherwise returns `CXChildVisit_Continue`.
 */
static enum CXChildVisitResult hasAnyAttr_vtor( CXCursor cursor,
                                                CXCursor vtor_par_csr,
                                                CXClientData data ) {
  (void)vtor_par_csr;
  (void)data;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  return clang_isAttribute( kind ) ? CXChildVisit_Break : CXChildVisit_Continue;
}

/**
 * A helper function for tidy_Cursor_hasMaybeUnusedAttr() that looks for a
 * "maybe unused" attribute.
 *
 * @remarks Libclang has no cursor kind for `[[maybe_unused]]` (or equivalent),
 * so it appears in an AST as an UnexposedAttr --- which means we have to look
 * through the cursor's tokens for it.
 *
 * @param cursor The cursor for the symbol in the AST being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data Not used.
 * @return Returns `CXChildVisit_Break` only if found or
 * `CXChildVisit_Continue` if not.
 *
 * @sa #ATTR_TOKENIZE_WINDOW_SIZE
 */
static enum CXChildVisitResult hasMaybeUnusedAttr_vtor( CXCursor cursor,
                                                        CXCursor vtor_par_csr,
                                                        CXClientData data ) {
  (void)vtor_par_csr;
  (void)data;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_UnexposedAttr )
    goto skip;

  CXSourceLocation const sloc = clang_getCursorLocation( cursor );
  CXFile    file;
  unsigned  offset;
  clang_getSpellingLocation(
    sloc, &file, /*line=*/NULL, /*col=*/NULL, &offset
  );
  if ( unlikely( file == NULL ) )
    goto skip;                          // LCOV_EXCL_LINE

  CXTranslationUnit const tu = clang_Cursor_getTranslationUnit( cursor );
  CXSourceLocation const start_sloc =
    clang_getLocationForOffset( tu, file, offset );
  CXSourceLocation const end_sloc =
    clang_getLocationForOffset( tu, file, offset + ATTR_TOKENIZE_WINDOW_SIZE );
  CXSourceRange const range = clang_getRange( start_sloc, end_sloc );

  CXToken *tokens;
  unsigned token_count;
  clang_tokenize( tu, range, &tokens, &token_count );

  bool found = false;
  for ( unsigned i = 0; i < token_count && !found; ++i ) {
    CXToken const token = tokens[i];
    CXTokenKind const token_kind = clang_getTokenKind( token );
    switch ( token_kind ) {
      case CXToken_Identifier:
        found = -1 != tidy_Token_isSpellingEqualToAny(
          tu, token, "maybe_unused", "__maybe_unused__", "unused", "__unused__"
        );
        break;
      case CXToken_Punctuation:
        if ( !tidy_Token_isSpellingEqualTo( tu, token, "::" ) )
          i = token_count;              // end of this attribute; stop
        break;
      default:
        /* suppress warning */;
    } // switch
  } // for

  clang_disposeTokens( tu, tokens, token_count );
  if ( found )
    return CXChildVisit_Break;

skip:
  return CXChildVisit_Continue;
}

/**
 * Helper function for tidy_Cursor_isDerivedFrom() that checks each base class,
 * recursively.
 *
 * @param cursor The cursor being visited.
 * @param vtor_par_csr The visit parent of \a cursor.
 * @param data A pointer to the (canonical) cursor of the class to look for.
 * @return Returns `CXChildVisit_Break` only if the class is found;
 * `CXChildVisit_Continue` otherwise.
 */
static enum CXChildVisitResult isDerivedFrom_vtor( CXCursor cursor,
                                                   CXCursor vtor_par_csr,
                                                   CXClientData data ) {
  (void)vtor_par_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_CXXBaseSpecifier )
    goto skip;

  CXCursor base_csr = tidy_Cursor_getBaseSpecifierClass( cursor );
  if ( tidy_Cursor_isInvalid( base_csr ) )
    goto skip;                          // e.g., "struct S : T" with T a param
  base_csr = clang_getCanonicalCursor( base_csr );

  assert( data != NULL );
  CXCursor const *const wanted_base_csr = data;

  if ( clang_equalCursors( base_csr, *wanted_base_csr ) ||
       tidy_Cursor_isDerivedFrom( base_csr, *wanted_base_csr ) ) {
    return CXChildVisit_Break;
  }

skip:
  return CXChildVisit_Continue;
}

/**
 * Helper function for tidy_Cursor_isOrInClassTemplate() that gets whether \a
 * cursor is, or is nested within, a class template, or a specialization of
 * one.
 *
 * @param cursor The cursor to check.
 * @param parent_fn The libclang function to use to get the parent of \a
 * cursor.
 * @return Returns `true` only if \a cursor is, or is nested within, a class
 * template.
 */
NODISCARD
static bool isOrInClassTemplate_impl( CXCursor cursor,
                                      getCursorParent_fn parent_fn ) {
  assert( parent_fn != NULL );

  for ( cursor = (*parent_fn)( cursor ); !tidy_Cursor_isInvalid( cursor );
        cursor = (*parent_fn)( cursor ) ) {
    enum CXCursorKind const kind = clang_getCursorKind( cursor );
    switch ( kind ) {
      case CXCursor_ClassDecl:
      case CXCursor_StructDecl:
      case CXCursor_UnionDecl:;
        CXCursor const tmpl_csr = clang_getSpecializedCursorTemplate( cursor );
        if ( !tidy_Cursor_isInvalid( tmpl_csr ) )
          return true;
        break;

      case CXCursor_ClassTemplate:
      case CXCursor_ClassTemplatePartialSpecialization:
        return true;

      case CXCursor_TranslationUnit:
        return false;

      default:
        /* suppress warning */;
    } // switch
  } // for

  return false;
}

/**
 * Gets whether \a cursor is, or is nested within, a class template, or a
 * specialization of one.
 *
 * @remarks Such cursors can't be matched via `clang_getCursorUSR()` since an
 * instantiation's USR (Unified Symbol Resolution) is different from its
 * declaration's.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is, or is nested within, a class
 * template.
 */
NODISCARD
static bool tidy_Cursor_isOrInClassTemplate( CXCursor cursor ) {
  return  isOrInClassTemplate_impl( cursor, &clang_getCursorSemanticParent ) ||
          isOrInClassTemplate_impl( cursor, &clang_getCursorLexicalParent  );
}

/**
 * Gets whether \a cursor is a class, class template, enumeration, namespace,
 * structure, or union declaration.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is a class, class template,
 * enumeration, namespace, structure, or union.
 *
 * @sa tidy_Cursor_isClassDecl()
 * @sa tidy_Cursor_isEnclosingScope()
 */
NODISCARD
static bool tidy_Cursor_isScopeDecl( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_ClassDecl:
    case CXCursor_ClassTemplate:
    case CXCursor_ClassTemplatePartialSpecialization:
    case CXCursor_EnumDecl:
    case CXCursor_Namespace:
    case CXCursor_StructDecl:
    case CXCursor_TypeAliasDecl:
    case CXCursor_TypedefDecl:
    case CXCursor_UnionDecl:
      return true;
    default:
      return false;
  } // switch
}

/**
 * Gets whether \a cursor is an unscoped enumeration constant declaration.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is an unscoped enumeration constant
 * declaration.
 */
NODISCARD
static bool tidy_Cursor_isUnscopedEnumConstantDecl( CXCursor cursor ) {
  enum CXCursorKind kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_EnumConstantDecl )
    return false;

  CXCursor const sem_par_csr = clang_getCursorSemanticParent( cursor );
  kind = clang_getCursorKind( sem_par_csr );
  if ( unlikely( kind != CXCursor_EnumDecl ) )
    return false;                       // LCOV_EXCL_LINE

  return !clang_EnumDecl_isScoped( sem_par_csr );
}

/**
 * Calls `clang_getCString()`, duplicates the result, and returns it.
 *
 * @param cxs The `CXString` to get and duplicate.  It is disposed of.
 * @return Returns a copy of the C string for \a cxs or NULL if \a cxs is NULL
 * or empty.
 */
NODISCARD
static char* tidy_dupCString( CXString cxs ) {
  char const *const cs = clang_getCString( cxs );
  char *const rv_cs = null_or_empty( cs ) ? NULL : strdup_or_exit( cs );
  clang_disposeString( cxs );
  return rv_cs;
}

/**
 * Gets the cursor for the identifier given by \a token within \a scope_csr,
 * but only if \a token actually is an identifier.
 *
 * @param tu The translation unit to use.
 * @param token The token to get the cursor for.
 * @param scope_csr The cursor of the scope to search within.
 * @return Returns said cursor; or an invalid cursor if \a token is an
 * identifier, but not found; or the null cursor if \a token is not an
 * identifier.
 *
 * @sa tidy_getCursorByName()
 */
NODISCARD
static CXCursor tidy_getCursorByNameToken( CXTranslationUnit tu, CXToken token,
                                           CXCursor scope_csr ) {
  CXTokenKind const token_kind = clang_getTokenKind( token );
  if ( token_kind != CXToken_Identifier )
    return clang_getNullCursor();       // LCOV_EXCL_LINE

  CXString const    token_cxs = clang_getTokenSpelling( tu, token );
  char const *const token_cs = clang_getCString( token_cxs );
  CXCursor const    rv_csr = tidy_getCursorByName( token_cs, scope_csr );

  clang_disposeString( token_cxs );
  return rv_csr;
}

/**
 * Similar to `clang_getCursorDefinition()` except if the definition is
 * invalid, returns \a cursor.
 *
 * @param cursor The cursor to get the definition for.
 * @return Returns the cursor for the definition of \a cursor or \a cursor.
 */
NODISCARD
CXCursor tidy_getCursorDefinition( CXCursor cursor ) {
  if ( !tidy_Cursor_isInvalid( cursor ) ) {
    CXCursor const def_csr = clang_getCursorDefinition( cursor );
    if ( !tidy_Cursor_isInvalid( def_csr ) )
      return def_csr;
  }
  return cursor;
}

////////// extern functions ///////////////////////////////////////////////////

bool tidy_Cursor_callsBaseConstructor( CXCursor ctor_csr,
                                       CXCursor base_cls_csr ) {
  callsBaseConstructor_data cbcd = {
    .find_base_cls_csr = clang_getCanonicalCursor( base_cls_csr )
  };
  clang_visitChildren( ctor_csr, &callsBaseConstructor_vtor, &cbcd );
  return cbcd.explicitly_calls_base_ctor;
}

CXCursor tidy_Cursor_getBaseSpecifierClass( CXCursor spec_csr ) {
  CXCursor cls_csr = clang_getCursorReferenced( spec_csr );
  if ( !tidy_Cursor_isClassDecl( cls_csr ) ) {
    //
    // The base is named via an alias (or libclang returned nothing): resolve
    // the canonical type instead, which is always the underlying class.
    //
    CXType type = clang_getCursorType( spec_csr );
           type = clang_getCanonicalType( type );
    cls_csr = clang_getTypeDeclaration( type );
  }
  return tidy_Cursor_isClassDecl( cls_csr ) ? cls_csr : clang_getNullCursor();
}


bool tidy_Cursor_getConstructorInfo( CXCursor cursor,
                                     tidy_ConstructorInfo *ctor_info ) {
  if ( unlikely( tidy_Cursor_isInvalid( cursor ) ) )
    return false;                       // LCOV_EXCL_LINE

  CXType type = clang_getCursorType( cursor );
         type = clang_getCanonicalType( type );

  CXCursor cls_csr = clang_getTypeDeclaration( type );
  if ( tidy_Cursor_isInvalid( cls_csr ) )
    cls_csr = cursor;

  if ( !tidy_Cursor_isClassDecl( cls_csr ) )
    return false;                       // LCOV_EXCL_LINE

  tidy_ConstructorInfo local_info;
  if ( ctor_info == NULL )
    ctor_info = &local_info;            // LCOV_EXCL_LINE

  *ctor_info = (tidy_ConstructorInfo){
    .def_ctor_csr = clang_getNullCursor()
  };
  CXCursor const cls_def_csr = tidy_getCursorDefinition( cls_csr );
  clang_visitChildren( cls_def_csr, &getConstructorInfo_vtor, ctor_info );

  bool has_ctor =
    !clang_Cursor_isNull( ctor_info->def_ctor_csr ) ||
    ctor_info->has_other_ctors;

  if ( !has_ctor ) {
    // If cls_csr is a template specialization, try again.
    CXCursor tmpl_csr = clang_getSpecializedCursorTemplate( cls_csr );
    if ( !tidy_Cursor_isInvalid( tmpl_csr ) ) {
      tmpl_csr = tidy_getCursorDefinition( tmpl_csr );
      clang_visitChildren( tmpl_csr, &getConstructorInfo_vtor, ctor_info );
    }
  }

  has_ctor =
    !clang_Cursor_isNull( ctor_info->def_ctor_csr ) ||
    ctor_info->has_other_ctors;
  return has_ctor;
}

CXCursor tidy_Cursor_getDefaultConstructor( CXCursor cls_csr ) {
  cls_csr = tidy_getCursorDefinition( cls_csr );
  CXCursor def_ctor_csr = clang_getNullCursor();
  clang_visitChildren( cls_csr, &getDefaultConstructor_vtor, &def_ctor_csr );
  return def_ctor_csr;
}

CXCursor tidy_Cursor_getDestructor( CXCursor cls_csr ) {
  if ( unlikely( tidy_Cursor_isInvalid( cls_csr ) ) )
    return cls_csr;                     // LCOV_EXCL_LINE
  CXCursor const cls_def_csr = tidy_getCursorDefinition( cls_csr );
  CXCursor dtor_csr = clang_getNullCursor();
  if ( !clang_visitChildren( cls_def_csr, &getDestructor_vtor, &dtor_csr ) ) {
    // If cls_csr is a template specialization, try again.
    CXCursor tmpl_csr = clang_getSpecializedCursorTemplate( cls_csr );
    if ( !tidy_Cursor_isInvalid( tmpl_csr ) ) {
      tmpl_csr = tidy_getCursorDefinition( tmpl_csr );
      clang_visitChildren( tmpl_csr, &getDestructor_vtor, &dtor_csr );
    }
  }

  return dtor_csr;
}

CXCursor tidy_Cursor_getFieldInitializer( CXCursor field_csr ) {
  CXCursor const init_csr = tidy_Cursor_getFirstExprChild( field_csr );
  if ( !tidy_Cursor_isInvalid( init_csr ) )
    return init_csr;

  getFieldInitializer_data gfid = {
    .field_csr = field_csr,
    .init_csr = clang_getNullCursor()
  };
  CXCursor const cls_csr = clang_getCursorSemanticParent( field_csr );
  clang_visitChildren( cls_csr, &getFieldInitializer_vtor, &gfid );
  return gfid.init_csr;
}

CXCursor tidy_Cursor_getFirstExprChild( CXCursor cursor ) {
  CXCursor expr_child_csr = clang_getNullCursor();
  clang_visitChildren( cursor, &getFirstExprChild_vtor, &expr_child_csr );
  return expr_child_csr;
}

CXCursor tidy_Cursor_getFunctionParamClass( CXCursor func_csr,
                                            unsigned param_idx ) {
  int const num_args = clang_Cursor_getNumArguments( func_csr );
  if ( num_args < 0 || param_idx >= STATIC_CAST( unsigned, num_args ) )
    return clang_getNullCursor();       // LCOV_EXCL_LINE

  CXCursor const arg_csr = clang_Cursor_getArgument( func_csr, param_idx );
  CXType type = clang_getCursorType( arg_csr );
         type = clang_getNonReferenceType( type );
         type = clang_getCanonicalType( type );
  CXCursor const cls_csr = clang_getTypeDeclaration( type );
  if ( tidy_Cursor_isClassDecl( cls_csr ) )
    return clang_getCanonicalCursor( cls_csr );
  return clang_getNullCursor();
}

int tidy_Cursor_getFunctionParamIndex( CXCursor func_csr, CXCursor param_csr ) {
  getFunctionParamIndex_data gfpid = { .find_param_csr = param_csr };
  if ( clang_visitChildren( func_csr, &getFunctionParamIndex_vtor, &gfpid ) )
    return STATIC_CAST( int, gfpid.param_idx );
  return -1;                            // LCOV_EXCL_LINE
}

CXCursor tidy_Cursor_getInheritedConstructor( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_Constructor )
    return clang_getNullCursor();

  CXCursor const cls_csr = clang_getCursorSemanticParent( cursor );
  if ( unlikely( tidy_Cursor_isInvalid( cls_csr ) ) )
    return clang_getNullCursor();       // LCOV_EXCL_LINE

  //
  // A constructor is named for its class unless it was inherited via a using
  // declaration (e.g., "using Base::Base;"), in which case libclang gives it
  // the base class's name, but it's still a member of (and located at the using
  // declaration in) the derived class.  This is a cheap check that avoids
  // searching the class for the great majority of constructors.
  //
  CXString const    cls_name_cxs = clang_getCursorSpelling( cls_csr );
  char const *const cls_name_cs =
    empty_if_null( clang_getCString( cls_name_cxs ) );
  bool const        is_inherited =
    !tidy_Cursor_isSpellingEqualTo( cursor, cls_name_cs );
  clang_disposeString( cls_name_cxs );
  if ( !is_inherited )
    return clang_getNullCursor();

  getInheritedConstructor_data gicd = {
    .ctor_sloc = clang_getCursorLocation( cursor ),
    .using_csr = clang_getNullCursor()
  };
  if ( !clang_visitChildren( cls_csr, &getInheritedConstructor_vtor, &gicd ) )
    return clang_getNullCursor();       // LCOV_EXCL_LINE

  //
  // The using declaration "references" the set of constructors it inherits
  // from the base class: pick the one having the same signature.
  //
  CXCursor const ref_csr = clang_getCursorReferenced( gicd.using_csr );
  if ( unlikely( tidy_Cursor_isInvalid( ref_csr ) ) )
    return clang_getNullCursor();       // LCOV_EXCL_LINE

  //
  // Find the constructor by locating the using declaration at the same
  // location as cursor in its class, then matching cursor by its display name
  // (signature) against the base class' constructors that the using
  // declaration inherits.
  //
  CXString const    ctor_name_cxs = clang_getCursorDisplayName( cursor );
  char const *const ctor_name_cs = clang_getCString( ctor_name_cxs );
  CXCursor          base_ctor_csr = clang_getNullCursor();

  if ( unlikely( null_if_empty( ctor_name_cs ) == NULL ) )
    goto done;                          // LCOV_EXCL_LINE

  unsigned const n = clang_getNumOverloadedDecls( ref_csr );
  for ( unsigned i = 0; i < n; ++i ) {
    CXCursor const    overload_csr = clang_getOverloadedDecl( ref_csr, i );
    CXString const    name_cxs = clang_getCursorDisplayName( overload_csr );
    char const *const name_cs = empty_if_null( clang_getCString( name_cxs ) );
    bool const        found = strcmp( name_cs, ctor_name_cs ) == 0;
    clang_disposeString( name_cxs );
    if ( found ) {
      base_ctor_csr = overload_csr;
      break;
    }
  } // for

done:
  clang_disposeString( ctor_name_cxs );
  return base_ctor_csr;
}

CXCursor tidy_Cursor_getPrimaryTemplateParam( CXCursor param_csr,
                                              CXCursor ool_mbr_csr ) {
  getPrimaryTemplateParam_data from = {
    .tmpl_param_csrs = ARRAY_INIT( sizeof(CXCursor) ),
    .orphans_only = true
  };
  getPrimaryTemplateParam_data to = {
    .tmpl_param_csrs = ARRAY_INIT( sizeof(CXCursor) )
  };

  clang_visitChildren( ool_mbr_csr, &getPrimaryTemplateParam_vtor, &from );
  CXCursor const mbr_par_csr = clang_getCursorSemanticParent( ool_mbr_csr );
  clang_visitChildren( mbr_par_csr, &getPrimaryTemplateParam_vtor, &to );

  CXCursor rv_csr = clang_getNullCursor();

  for ( size_t i = 0; i < from.tmpl_param_csrs.len &&
                      i < to.tmpl_param_csrs.len; ++i ) {
    CXCursor const *const from_csr = array_at_nc( &from.tmpl_param_csrs, i );
    if ( clang_equalCursors( *from_csr, param_csr ) ) {
      CXCursor const *const to_csr = array_at_nc( &to.tmpl_param_csrs, i );
      rv_csr = *to_csr;
      break;
    }
  } // for

  array_cleanup( &from.tmpl_param_csrs, /*free_fn=*/NULL );
  array_cleanup( &to.tmpl_param_csrs, /*free_fn=*/NULL );
  return rv_csr;
}

char* tidy_Cursor_getScopedDisplayName( CXCursor cursor ) {
  return getScopedName_thunk( cursor, &clang_getCursorDisplayName );
}

char* tidy_Cursor_getScopedSpelling( CXCursor cursor ) {
  return getScopedName_thunk( cursor, &clang_getCursorSpelling );
}

CXCursor tidy_Cursor_getTemplateParamIndex( CXCursor tmpl_csr,
                                            unsigned index ) {
  getTemplateParamIndex_data gtpid = {
    .find_idx = index,
    .found_csr = clang_getNullCursor()
  };
  tidy_visitClassChildren( tmpl_csr, &getTemplateParamIndex_vtor, &gtpid );
  return gtpid.found_csr;
}

CXCursor tidy_Cursor_getUnderlyingTypeDecl( CXCursor cursor ) {
  if ( unlikely( tidy_Cursor_isInvalid( cursor ) ) )
    return cursor;                      // LCOV_EXCL_LINE

  CXType  type = clang_getCursorType( cursor );
          type = tidy_Type_getUnderlyingType( type );

  cursor = clang_getTypeDeclaration( type );
  return tidy_getCursorDefinition( cursor );
}

bool tidy_Cursor_hasAnyAttr( CXCursor cursor ) {
  if ( clang_Cursor_hasAttrs( cursor ) &&
       clang_visitChildren( cursor, &hasAnyAttr_vtor, NULL ) ) {
    return true;
  }

  CXType const type = clang_getCursorType( cursor );
  switch ( type.kind ) {
    case CXType_FunctionNoProto:
    case CXType_FunctionProto:
      //
      // In libclang, some attributes, e.g., noreturn, are absorbed into a
      // function's type and have no attribute cursor, but they still appear in
      // the type's spelling.  So, for functions only, look at the spelling of
      // its type.
      //
      break;
    default:
      return false;
  } // switch

  //
  // To complicate matters, the type's spelling includes paramters that may
  // have their own attributes, e.g., the function 'f' has a parameter 'p'
  // that's a pointer to no-return function taking char and returning int:
  //
  //      void f( int (*p)(char) __attribute__((noreturn)) )
  //
  // Hence, we have to scan the spelling ignoring everything inside parentheses
  // since that belongs to parameter types. Only attributes outside parentheses
  // matter.
  //
  bool              found_zero_depth_attr = false;
  int               paren_depth = 0;
  CXString const    type_cxs = clang_getTypeSpelling( type );
  char const *const type_cs = clang_getCString( type_cxs );

  for ( char const *s = type_cs; !found_zero_depth_attr && *s != '\0'; ++s ) {
    switch ( *s ) {
      case '(':
        ++paren_depth;
        break;
      case ')':
        --paren_depth;
        break;
      default:
        if ( paren_depth == 0 && STRNCMPLIT( s, "__attribute__" ) == 0 )
          found_zero_depth_attr = true;
        break;
    } // switch
  } // for

  clang_disposeString( type_cxs );
  return found_zero_depth_attr;
}

bool tidy_Cursor_hasMaybeUnusedAttr( CXCursor cursor ) {
  return  clang_Cursor_hasAttrs( cursor ) &&
          clang_visitChildren( cursor, &hasMaybeUnusedAttr_vtor, NULL );
}

bool tidy_Cursor_inAnonymousClass( CXCursor cursor ) {
  while ( !tidy_Cursor_isInvalid( cursor ) ) {
    enum CXCursorKind const kind = clang_getCursorKind( cursor );
    if ( kind == CXCursor_TranslationUnit )
      break;
    if ( tidy_Cursor_isClassDecl( cursor ) &&
         clang_Cursor_isAnonymous( cursor ) ) {
      return true;
    }
    cursor = clang_getCursorSemanticParent( cursor );
  } // while

  return false;
}

bool tidy_Cursor_inBlockScope( CXCursor cursor ) {
  cursor = clang_getCursorLexicalParent( cursor );
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_Constructor:
    case CXCursor_ConversionFunction:
    case CXCursor_CXXMethod:
    case CXCursor_Destructor:
    case CXCursor_FunctionDecl:
    case CXCursor_FunctionTemplate:
      return true;
    default:
      return false;
  } // switch
}

bool tidy_Cursor_inFileScope( CXCursor cursor ) {
  CXCursor const lex_par_csr = clang_getCursorLexicalParent( cursor );
  enum CXCursorKind const lex_par_kind = clang_getCursorKind( lex_par_csr );
  switch ( lex_par_kind ) {
    case CXCursor_LinkageSpec:
    case CXCursor_Namespace:
    case CXCursor_TranslationUnit:
      return true;
    default:
      return false;
  } // switch
}

bool tidy_Cursor_inFunctionScope( CXCursor cursor ) {
  cursor = clang_getCursorSemanticParent( cursor );
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_Constructor:
    case CXCursor_ConversionFunction:
    case CXCursor_CXXMethod:
    case CXCursor_Destructor:
    case CXCursor_FunctionDecl:
    case CXCursor_FunctionTemplate:
      return true;
    default:
      return false;
  } // switch
}

bool tidy_Cursor_inLinkageSpec( CXCursor cursor ) {
  CXCursor lex_par_csr = clang_getCursorLexicalParent( cursor );
  for (;;) {
    enum CXCursorKind const lex_par_kind = clang_getCursorKind( lex_par_csr );
    switch ( lex_par_kind ) {
      case CXCursor_LinkageSpec:
        return true;
      case CXCursor_Namespace:
        lex_par_csr = clang_getCursorLexicalParent( lex_par_csr );
        break;
      default:
        return false;
    } // switch
  } // for
}

bool tidy_Cursor_inMacro( CXCursor cursor ) {
  CXSourceLocation const sloc = clang_getCursorLocation( cursor );

  CXFile    spell_file, exp_file;
  unsigned  spell_line, spell_col, exp_line, exp_col;

  clang_getSpellingLocation(
    sloc, &spell_file, &spell_line, &spell_col, /*offset=*/NULL
  );
  clang_getExpansionLocation(
    sloc, &exp_file, &exp_line, &exp_col, /*offset=*/NULL
  );

  return !clang_File_isEqual( spell_file, exp_file ) ||
         spell_line != exp_line ||
         spell_col  != exp_col;
}

bool tidy_Cursor_isClassDecl( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_ClassDecl:
    case CXCursor_ClassTemplate:
    case CXCursor_ClassTemplatePartialSpecialization:
    case CXCursor_StructDecl:
    case CXCursor_UnionDecl:
      return true;
    default:
      return false;
  } // switch
}

bool tidy_Cursor_isClassFunction( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_Constructor:
    case CXCursor_ConversionFunction:
    case CXCursor_CXXMethod:
    case CXCursor_Destructor:
    case CXCursor_FunctionTemplate:     // member function template
      return true;
    default:
      return false;
  } // switch
}

bool tidy_Cursor_isDerivedFrom( CXCursor cls_csr, CXCursor base_csr ) {
  return  tidy_Cursor_isClassDecl( cls_csr ) &&
          tidy_visitClassChildren( cls_csr, &isDerivedFrom_vtor, &base_csr );
}

bool tidy_Cursor_isEnclosingScope( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_ClassDecl:
    case CXCursor_ClassTemplate:
    case CXCursor_ClassTemplatePartialSpecialization:
    case CXCursor_Constructor:
    case CXCursor_ConversionFunction:
    case CXCursor_CXXMethod:
    case CXCursor_Destructor:
    case CXCursor_FunctionDecl:
    case CXCursor_FunctionTemplate:
    case CXCursor_Namespace:
    case CXCursor_StructDecl:
    case CXCursor_UnionDecl:
      return true;
    default:
      return false;
  } // switch
}

bool tidy_Cursor_isExternalGlobalFunction( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_FunctionDecl )
    return false;
  CXCursor const sem_par_csr = clang_getCursorSemanticParent( cursor );
  enum CXCursorKind const sem_par_kind = clang_getCursorKind( sem_par_csr );
  if ( sem_par_kind != CXCursor_TranslationUnit )
    return false;
  if ( !tidy_Cursor_isExternalLinkage( cursor ) )
    return false;

  return true;
}

bool tidy_Cursor_isForwardDeclarable( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_ClassDecl:
    case CXCursor_EnumDecl:
    case CXCursor_StructDecl:
    case CXCursor_UnionDecl:
      return !clang_Cursor_isAnonymous( cursor );

    case CXCursor_ClassTemplate:
    case CXCursor_ClassTemplatePartialSpecialization:
    case CXCursor_Constructor:
    case CXCursor_ConversionFunction:
    case CXCursor_CXXMethod:
    case CXCursor_Destructor:
    case CXCursor_FunctionDecl:
    case CXCursor_FunctionTemplate:
    case CXCursor_VarDecl:
      return true;

    default:
      return false;
  } // switch
}

bool tidy_Cursor_isImplicitMember( CXCursor cursor ) {
  CXCursor const sem_par_csr = clang_getCursorSemanticParent( cursor );
  CXSourceLocation const cursor_sloc = clang_getCursorLocation( cursor );
  CXSourceLocation const parent_sloc = clang_getCursorLocation( sem_par_csr );
  return clang_equalLocations( cursor_sloc, parent_sloc );
}

bool tidy_Cursor_isLocalVarDecl( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  return kind == CXCursor_VarDecl && tidy_Cursor_inFunctionScope( cursor );
}

bool tidy_Cursor_isOrphanTemplateParam( CXCursor cursor ) {
  if ( !tidy_Cursor_isTemplateParam( cursor ) )
    return false;
  CXCursor const sem_par_csr = clang_getCursorSemanticParent( cursor );
  enum CXCursorKind const sem_par_kind = clang_getCursorKind( sem_par_csr );
  switch ( sem_par_kind ) {
    case CXCursor_ClassTemplate:
    case CXCursor_ClassTemplatePartialSpecialization:
    case CXCursor_FunctionTemplate:
    case CXCursor_TypeAliasTemplateDecl:
    case CXCursor_TemplateTemplateParameter:
      return false;
    default:
      return true;
  } // switch
}

bool tidy_Cursor_isReservedName( CXCursor cursor, enum CXLanguageKind lang ) {
  bool              is_reserved = false;
  CXString const    name_cxs = clang_getCursorSpelling( cursor );
  char const *const name = clang_getCString( name_cxs );

  if ( null_or_empty( name ) )
    goto done;                          // LCOV_EXCL_LINE

  if ( name[0] == '_' ) {
    if ( name[1] == '_' || isupper( STATIC_CAST( unsigned char, name[1] ) ) ) {
      is_reserved = true;
    }
    else {
      switch ( lang ) {
        case CXLanguage_C:;
          enum CXLinkageKind const linkage = clang_getCursorLinkage( cursor );
          if ( linkage == CXLinkage_External )
            is_reserved = true;
          break;
        case CXLanguage_CPlusPlus:;
          CXCursor const sem_par_csr = clang_getCursorSemanticParent( cursor );
          enum CXCursorKind const sem_par_kind =
            clang_getCursorKind( sem_par_csr );
          if ( sem_par_kind == CXCursor_TranslationUnit )
            is_reserved = true;
          break;
        default:
          /* suppress warning */;
      } // switch
    }
  }
  else if ( lang == CXLanguage_CPlusPlus && strstr( name, "__" ) != NULL ) {
    is_reserved = true;
  }

done:
  clang_disposeString( name_cxs );
  return is_reserved;
}

bool tidy_Cursor_isSpellingEqualTo( CXCursor cursor, char const *value ) {
  assert( value != NULL );

  CXString const    cxs = clang_getCursorSpelling( cursor );
  char const *const cs = empty_if_null( clang_getCString( cxs ) );
  int const         cmp = strcmp( cs, value );

  clang_disposeString( cxs );
  return cmp == 0;
}

int tidy_Cursor_isSpellingEqualToAny_impl( CXCursor cursor,
                                           char const *values[static 1] ) {
  assert( values != NULL );

  CXString const    cxs = clang_getCursorSpelling( cursor );
  char const *const cs = empty_if_null( clang_getCString( cxs ) );

  int equal_idx = -1;

  for ( int i = 0; values[i] != NULL; ++i ) {
    if ( strcmp( cs, values[i] ) == 0 ) {
      equal_idx = i;
      break;
    }
  } // for

  clang_disposeString( cxs );
  return equal_idx;
}

bool tidy_Cursor_isTemplateParam( CXCursor cursor ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_NonTypeTemplateParameter:
    case CXCursor_TemplateTemplateParameter:
    case CXCursor_TemplateTypeParameter:
      return true;
    default:
      return false;
  } // switch
}

bool tidy_Cursor_redeclarationAffectsInline( CXCursor dec_csr,
                                             CXCursor canon_csr ) {
  bool const   dec_is_inline = clang_Cursor_isFunctionInlined( dec_csr );
  bool const canon_is_inline = clang_Cursor_isFunctionInlined( canon_csr );
  if ( !dec_is_inline && !canon_is_inline )
    return false;

  enum CX_StorageClass const dec_storage =
    clang_Cursor_getStorageClass( dec_csr );
  enum CX_StorageClass const canon_storage =
    clang_Cursor_getStorageClass( canon_csr );

  bool const   dec_is_extern =   dec_storage == CX_SC_Extern;
  bool const canon_is_extern = canon_storage == CX_SC_Extern;

  return dec_is_inline != canon_is_inline || dec_is_extern != canon_is_extern;
}

char* tidy_dupCursorSpelling( CXCursor cursor ) {
  if ( unlikely( tidy_Cursor_isInvalid( cursor ) ) )
    return NULL;                        // LCOV_EXCL_LINE
  CXString const name_cxs = clang_getCursorSpelling( cursor );
  return tidy_dupCString( name_cxs );
}

// LCOV_EXCL_START: only called from code that's also excluded from coverage.
CXString tidy_File_getRealPathName( CXFile file ) {
  assert( file != NULL );

  CXString          abs_path_cxs = clang_File_tryGetRealPathName( file );
  char const *const abs_path = clang_getCString( abs_path_cxs );

  if ( unlikely( null_or_empty( abs_path ) ) ) {
    clang_disposeString( abs_path_cxs );
    abs_path_cxs = clang_getFileName( file );
  }

  return abs_path_cxs;
}
// LCOV_EXCL_STOP

fnv1a_t tidy_FileUniqueID_hash( CXFileUniqueID const *fuid ) {
  fnv1a_t hash = FNV1A_INIT;
  for ( unsigned i = 0; i < ARRAY_SIZE( ((CXFileUniqueID*)0)->data ); ++i )
    hash = fnv1a64_mem( hash, &fuid->data[i], sizeof fuid->data[i] );
  return hash;
}

CXCursor tidy_getCursorByName( char const *name, CXCursor scope_csr ) {
  assert( name != NULL );

  getCursorByName_data gcbnd = {
    .find_name = name,
    .found_csr = clang_getNullCursor(),
    .skip_csr = clang_getNullCursor()
  };

  while ( !tidy_Cursor_isInvalid( scope_csr ) ) {
    clang_visitChildren( scope_csr, &getCursorByName_vtor, &gcbnd );
    if ( !clang_Cursor_isNull( gcbnd.found_csr ) )
      return gcbnd.found_csr;
    enum CXCursorKind const kind = clang_getCursorKind( scope_csr );
    if ( kind == CXCursor_TranslationUnit )
      break;
    enum CXLanguageKind const lang = clang_getCursorLanguage( scope_csr );
    gcbnd.cxx_recurse_into_scope = lang == CXLanguage_CPlusPlus;
    gcbnd.skip_csr = scope_csr;
    scope_csr = clang_getCursorSemanticParent( scope_csr );
  } // while

  return (CXCursor){ .kind = CXCursor_NoDeclFound };
}

CXSourceRange tidy_getCursorExtent( CXCursor cursor ) {
  CXSourceRange const range = clang_getCursorExtent( cursor );
  CXSourceLocation    start_sloc = clang_getRangeStart( range );
  CXSourceLocation    end_sloc = clang_getRangeEnd( range );

  CXFile start_file, end_file;
  unsigned start_offset, end_offset;

  clang_getFileLocation(
    start_sloc, &start_file, /*line=*/NULL, /*column=*/NULL, &start_offset
  );
  clang_getFileLocation(
    end_sloc, &end_file, /*line=*/NULL, /*column=*/NULL, &end_offset
  );

  if ( start_file == NULL || !clang_File_isEqual( start_file, end_file ) )
    return range;                       // LCOV_EXCL_LINE

  CXTranslationUnit const tu = clang_Cursor_getTranslationUnit( cursor );

  start_sloc = clang_getLocationForOffset( tu, start_file, start_offset );
  end_sloc   = clang_getLocationForOffset( tu, end_file, end_offset );

  return clang_getRange( start_sloc, end_sloc );
}

CXFile tidy_getCursorLocation_File( CXCursor cursor ) {
  CXSourceLocation const sloc = clang_getCursorLocation( cursor );
  return tidy_getLocation_File( sloc );
}

char* tidy_getCursorUSR( CXCursor cursor ) {
  cursor = clang_getCanonicalCursor( cursor );

  //
  // For a member of an implicit class template instantiation, use the member
  // of the template it was instantiated from so that both have the same key.
  //
  for (;;) {
    CXCursor const tmpl_csr = clang_getSpecializedCursorTemplate( cursor );
    if ( tidy_Cursor_isInvalid( tmpl_csr ) )
      break;
    cursor = clang_getCanonicalCursor( tmpl_csr );
  } // for

  if ( !tidy_Cursor_isOrInClassTemplate( cursor ) ) {
    CXString const usr_cxs = clang_getCursorUSR( cursor );
    char *const usr = tidy_dupCString( usr_cxs );
    if ( usr != NULL )
      return usr;
  }

  //
  // For some cursor kinds, libclang returns an empty string for its USR.  But
  // we _really_ want a USR, so sythesize our own using the cursor's location.
  //
  CXSourceLocation const sloc = clang_getCursorLocation( cursor );
  CXFile file;
  unsigned line, col;
  clang_getSpellingLocation( sloc, &file, &line, &col, /*offset=*/NULL );
  if ( unlikely( file == NULL ) )
    return NULL;                        // LCOV_EXCL_LINE

  CXString const    path_cxs = clang_getFileName( file );
  char const *const path_cs = path_no_dot_slash( clang_getCString( path_cxs ) );
  CXString const    label_cxs = clang_getCursorSpelling( cursor );
  char const *const label_cs = clang_getCString( label_cxs );

  char *usr = NULL;
  asprintf_or_exit( &usr, "tidy:%s@%u@%u@%s", path_cs, line, col, label_cs );

  clang_disposeString( label_cxs );
  clang_disposeString( path_cxs );
  return usr;
}

CXFileUniqueID tidy_getFileUniqueID( CXFile file ) {
  assert( file != NULL );

  CXFileUniqueID fuid;
  if ( unlikely( clang_getFileUniqueID( file, &fuid ) != 0 ) ) {
    // LCOV_EXCL_START
    //
    // clang_getFileUniqueID() failed, but we still want an ID: get a hash of
    // its full path.
    //
    CXString const    abs_path_cxs = tidy_File_getRealPathName( file );
    char const *const abs_path = clang_getCString( abs_path_cxs );
    fnv1a_t const     hash = fnv1a_str( abs_path );

    clang_disposeString( abs_path_cxs );

    fuid = (CXFileUniqueID){
      .data = { STATIC_CAST( CXFileUniqueID_data_t, hash ) }
    };
    // LCOV_EXCL_STOP
  }

  return fuid;
}

CXFile tidy_getLocation_File( CXSourceLocation sloc ) {
  CXFile file = tidy_getSpellingLocation_File( sloc );

  if ( file == NULL ) {
    //
    // If tidy_getSpellingLocation_File() returns NULL, it can mean that the
    // symbol was formed via preprocessor token pasting, e.g., foo_ ## bar:
    // fall back to tidy_getFileLocation_File().
    //
    file = tidy_getFileLocation_File( sloc );
  }

  return file;
}

CXCursor tidy_getSpecializedCursorTemplate( CXCursor cursor ) {
  CXCursor const tmpl_csr = clang_getSpecializedCursorTemplate( cursor );
  if ( tidy_Cursor_isInvalid( tmpl_csr ) )
    return cursor;

  //
  // An implicit instantiation has the same location as its pattern; an
  // explicit specialization (template<> ...) is written elsewhere and is a
  // symbol in its own right, so leave it alone.
  //
  CXSourceLocation const sloc  = clang_getCursorLocation( cursor );
  CXSourceLocation const tmpl_sloc = clang_getCursorLocation( tmpl_csr );
  return clang_equalLocations( sloc, tmpl_sloc ) ? tmpl_csr : cursor;
}

bool tidy_isCursorDefinition( CXCursor cursor ) {
  if ( clang_isCursorDefinition( cursor ) )
    return true;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_VarDecl )
    return false;

  enum CX_StorageClass const storage = clang_Cursor_getStorageClass( cursor );
  if ( storage == CX_SC_Extern ) {
    CXCursor const init_csr = tidy_Cursor_getFirstExprChild( cursor );
    return !clang_Cursor_isNull( init_csr );
  }

  CXCursor const sem_par_csr = clang_getCursorSemanticParent( cursor );
  if ( tidy_Cursor_isClassDecl( sem_par_csr ) ) {
    CXCursor const init_csr = tidy_Cursor_getFirstExprChild( cursor );
    return !clang_Cursor_isNull( init_csr );
  }

  return true;
}

bool tidy_isEscapedNewline( CXTranslationUnit tu, CXToken const *tokens,
                            unsigned token_idx ) {
  assert( tokens != NULL );
  assert( token_idx > 0 );

  CXSourceRange const prev_range =
    clang_getTokenExtent( tu, tokens[ token_idx - 1 ] );
  CXSourceRange const curr_range =
    clang_getTokenExtent( tu, tokens[ token_idx ] );
  CXSourceLocation const prev_sloc = clang_getRangeEnd( prev_range );
  CXSourceLocation const curr_sloc = clang_getRangeStart( curr_range );

  CXFile prev_file, curr_file;
  unsigned prev_offset, curr_offset;
  clang_getSpellingLocation(
    prev_sloc, &prev_file, /*line=*/NULL, /*column=*/NULL, &prev_offset
  );
  clang_getSpellingLocation(
    curr_sloc, &curr_file, /*line=*/NULL, /*column=*/NULL, &curr_offset
  );
  if ( prev_file == NULL || !clang_File_isEqual( prev_file, curr_file ) )
    return false;

  size_t source_len;
  char const *const source_text =
    clang_getFileContents( tu, prev_file, &source_len );
  if ( unlikely( source_text == NULL ) )
    return false;                       // LCOV_EXCL_LINE

  bool saw_backslash = false;
  for ( unsigned i = prev_offset; i < curr_offset && i < source_len; ++i ) {
    switch ( source_text[i] ) {
      case '\\':
        saw_backslash = true;
        break;
      case '\n':
      case '\r':
        if ( !saw_backslash )
          return false;
        saw_backslash = false;
        break;
    } // switch
  } // for

  return true;
}

bool tidy_spellingLocation_isEqual( CXSourceLocation i_sloc,
                                    CXSourceLocation j_sloc ) {
  CXFile    i_file, j_file;
  unsigned  i_line, i_col, j_line, j_col;

  clang_getSpellingLocation(
    i_sloc, &i_file, &i_line, &i_col, /*offset=*/NULL
  );
  clang_getSpellingLocation(
    j_sloc, &j_file, &j_line, &j_col, /*offset=*/NULL
  );

  return  i_line == j_line && i_col == j_col &&
          clang_File_isEqual( i_file, j_file );
}

bool tidy_Location_isFromFile( CXSourceLocation sloc, CXFile file ) {
  if ( unlikely( file == NULL ) )
    return false;                       // LCOV_EXCL_LINE
  CXFile const loc_file = tidy_getFileLocation_File( sloc );
  return loc_file != NULL && clang_File_isEqual( loc_file, file );
}

bool tidy_Token_continuesLine( CXTranslationUnit tu, CXToken const tokens[],
                               unsigned token_idx, unsigned *pend_line ) {
  assert( tokens != NULL );
  assert( pend_line != NULL );

  unsigned const token_line =
    tidy_getTokenLocation_Line( tu, tokens[ token_idx ] );

  if ( token_line > *pend_line &&
       !tidy_isEscapedNewline( tu, tokens, token_idx ) ) {
    return false;
  }

  CXSourceRange const range = clang_getTokenExtent( tu, tokens[ token_idx ] );
  CXSourceLocation const end_sloc = clang_getRangeEnd( range );
  *pend_line = tidy_getSpellingLocation_Line( end_sloc );

  return true;
}

CXToken const* tidy_Token_getNext( CXToken const tokens[], unsigned token_count,
                                   unsigned *ptoken_idx ) {
  assert( ptoken_idx != NULL );

  CXToken const *pnext_token = NULL;
  unsigned i;

  for ( i = *ptoken_idx + 1; i < token_count; ++i ) {
    CXTokenKind const token_kind = clang_getTokenKind( tokens[i] );
    if ( token_kind != CXToken_Comment ) {
      pnext_token = &tokens[i];
      break;
    }
  } // for

  *ptoken_idx = i;
  return pnext_token;
}

bool tidy_Token_getNextCPPDirective( CXTranslationUnit tu,
                                     CXToken const tokens[],
                                     unsigned token_count,
                                     unsigned *ptoken_idx,
                                     unsigned *pend_line ) {
  assert( tokens != NULL );
  assert( ptoken_idx != NULL );
  assert( pend_line != NULL );

  for ( unsigned i = *ptoken_idx; i < token_count; ++i ) {
    CXSourceLocation const sloc = clang_getTokenLocation( tu, tokens[i] );
    if ( clang_Location_isInSystemHeader( sloc ) )
      continue;
    CXTokenKind token_kind = clang_getTokenKind( tokens[i] );
    if ( token_kind != CXToken_Punctuation )
      continue;
    if ( !tidy_Token_isSpellingEqualTo( tu, tokens[i], "#" ) )
      continue;

    unsigned end_line = tidy_getSpellingLocation_Line( sloc );
    for ( unsigned j = i + 1;
          j < token_count &&
          tidy_Token_continuesLine( tu, tokens, j, &end_line );
          ++j ) {
      token_kind = clang_getTokenKind( tokens[j] );
      if ( token_kind != CXToken_Comment ) {
        *ptoken_idx = j;
        *pend_line = end_line;
        return true;
      }
    } // for
  } // for

  return false;
}

CXToken const* tidy_Token_getPrev( CXToken const tokens[], int *ptoken_idx ) {
  assert( ptoken_idx != NULL );

  CXToken const *pprev_token = NULL;
  int i;

  for ( i = *ptoken_idx - 1; i >= 0; --i ) {
    CXTokenKind const token_kind = clang_getTokenKind( tokens[i] );
    if ( token_kind != CXToken_Comment ) {
      pprev_token = &tokens[i];
      break;
    }
  } // for

  *ptoken_idx = i;
  return pprev_token;
}

CXCursor tidy_Token_getScopedNameCursor( CXTranslationUnit tu,
                                         CXToken const tokens[],
                                         unsigned token_count,
                                         unsigned *ptoken_idx,
                                         CXCursor scope_csr,
                                         enum CXLanguageKind lang ) {
  assert( ptoken_idx != NULL );
  unsigned token_idx = *ptoken_idx;

  CXCursor rv_csr =
    tidy_getCursorByNameToken( tu, tokens[ *ptoken_idx ], scope_csr );

  if ( lang == CXLanguage_CPlusPlus ) {
    while ( !tidy_Cursor_isInvalid( rv_csr ) ) {
      unsigned next_idx = token_idx;
      CXToken const *t;

      // Look for "::".
      if ( (t = tidy_Token_getNext( tokens, token_count, &next_idx )) == NULL )
        break;
      if ( !tidy_Token_isScopeQualifier( tu, *t ) )
        break;

      // Look for an identifier.
      if ( (t = tidy_Token_getNext( tokens, token_count, &next_idx )) == NULL )
        break;
      CXCursor const next_csr = tidy_getCursorByNameToken( tu, *t, rv_csr );
      if ( unlikely( tidy_Cursor_isInvalid( next_csr ) ) )
        break;                          // LCOV_EXCL_LINE

      rv_csr = next_csr;
      token_idx = next_idx;
    } // while

    *ptoken_idx = token_idx;
  }

  return rv_csr;
}

bool tidy_Token_isScopeQualifier( CXTranslationUnit tu, CXToken token ) {
  CXTokenKind const token_kind = clang_getTokenKind( token );
  if ( token_kind != CXToken_Punctuation )
    return false;
  return tidy_Token_isSpellingEqualTo( tu, token, "::" );
}

bool tidy_Token_isSpellingEqualTo( CXTranslationUnit tu, CXToken token,
                                   char const *value ) {
  assert( value != NULL );

  CXString const    cxs = clang_getTokenSpelling( tu, token );
  char const *const cs = empty_if_null( clang_getCString( cxs ) );
  int const         cmp = strcmp( cs, value );

  clang_disposeString( cxs );
  return cmp == 0;
}

int tidy_Token_isSpellingEqualToAny_impl( CXTranslationUnit tu, CXToken token,
                                          char const *values[static 1] ) {
  assert( values != NULL );

  CXString const    cxs = clang_getTokenSpelling( tu, token );
  char const *const cs = empty_if_null( clang_getCString( cxs ) );

  int equal_idx = -1;

  for ( int i = 0; values[i] != NULL; ++i ) {
    if ( strcmp( cs, values[i] ) == 0 ) {
      equal_idx = i;
      break;
    }
  } // for

  clang_disposeString( cxs );
  return equal_idx;
}

CXType tidy_Type_getUnderlyingType( CXType type ) {
  type = clang_getCanonicalType( type );
  type = clang_getNonReferenceType( type );

  for ( bool done = false; !done; ) {
    switch ( type.kind ) {
      case CXType_ConstantArray:
      case CXType_DependentSizedArray:
      case CXType_IncompleteArray:
      case CXType_VariableArray:
        type = clang_getElementType( type );
        type = clang_getCanonicalType( type );
        break;
      default:
        done = true;
    } // switch
  } // for

  return type;
}

bool tidy_Type_isSpellingEqualTo( CXType type, char const *value ) {
  assert( value != NULL );

  CXString const    cxs = clang_getTypeSpelling( type );
  char const *const cs = empty_if_null( clang_getCString( cxs ) );
  int const         cmp = strcmp( cs, value );

  clang_disposeString( cxs );
  return cmp == 0;
}

unsigned tidy_visitClassChildren( CXCursor cls_csr, CXCursorVisitor visitor,
                                  CXClientData data ) {
  assert( tidy_Cursor_isClassDecl( cls_csr ) );
  CXCursor const cls_def_csr = tidy_getCursorDefinition( cls_csr );
  return clang_visitChildren( cls_def_csr, visitor, data );
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/// @cond DOXYGEN_IGNORE

extern inline bool tidy_Cursor_isInSystemHeader( CXCursor );
extern inline bool tidy_Cursor_isInvalid( CXCursor );
extern inline bool tidy_Cursor_isExternalLinkage( CXCursor );
extern inline int tidy_FileUniqueID_cmp( CXFileUniqueID const*,
                                         CXFileUniqueID const* );
extern inline CXFile tidy_getFileLocation_File( CXSourceLocation );
extern inline CXFile tidy_getSpellingLocation_File( CXSourceLocation );
extern inline unsigned tidy_getSpellingLocation_Line( CXSourceLocation );
extern inline unsigned tidy_getSpellingLocation_offset( CXSourceLocation );
extern inline unsigned tidy_getTokenLocation_Line( CXTranslationUnit, CXToken );
extern inline bool tidy_Type_isReference( CXType );

/// @endcond

/* vim:set et sw=2 ts=2: */
