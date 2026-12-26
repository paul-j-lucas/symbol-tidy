/*
**      symbol-tidy -- Symbol tidier
**      src/cxx_range_for.c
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
 * Defines functions for dealing with C++ range-based `for` statements and the
 * `begin()` and `end()` functions they call.
 */

// local
#include "pjl_config.h"
#include "cxx_range_for.h"
#include "array.h"
#include "clang_util.h"
#include "cxx_adl.h"
#include "cxx_util.h"
#include "fnv1a.h"
#include "hash_table.h"
#include "options.h"
#include "str_util.h"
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
#include <string.h>

/// @endcond

/**
 * @addtogroup tidy-cxx-range-for-group
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct cxx_begin_end_fn   cxx_begin_end_fn;
typedef struct cxx_dep_range_for  cxx_dep_range_for;
typedef struct cxx_fn_template    cxx_fn_template;

////////// structs ////////////////////////////////////////////////////////////

/**
 * A `begin()` or `end()` function that a range-based `for` statement could
 * call.
 */
struct cxx_begin_end_fn {
  CXCursor  fn_csr;                     ///< The function's cursor.
  bool      is_const;                   ///< Does it require a `const` range?
};

/**
 * A range-based `for` statement whose range's type is dependent.
 */
struct cxx_dep_range_for {
  tidy_symbol  *from_sym;               ///< Symbol containing the statement.
  tidy_symbol  *fn_tmpl_sym;            ///< Function template of the range.
  int           param_idx;              ///< Index of the range's parameter.
  bool          is_const;               ///< Is the range `const`?
  bool          maybe_const;            ///< May it be `const` if instantiated?
};

/**
 * An instantiation of a function template.
 */
struct cxx_fn_template {
  tidy_symbol  *tmpl_sym;               ///< The function template's symbol.
  CXCursor      spec_csr;               ///< The specialization's cursor.
};

////////// local functions ////////////////////////////////////////////////////

static enum CXChildVisitResult
            cxx_find_begin_end_visitor( CXCursor, CXCursor, CXClientData );

NODISCARD
static bool cxx_find_begin_end_members( CXCursor, symbols_visitor_data* ),
            cxx_find_begin_end_non_members( CXCursor, symbols_visitor_data* ),
            cxx_is_begin_end_signature( CXCursor, bool, CXCursor* );

static void stats_print( verbose_stat_ctx* );

////////// local variables ////////////////////////////////////////////////////

/**
 * All `begin()` and `end()` functions seen so far in the translation unit
 * being tidied that have the signature of one that a range-based `for`
 * statement could call.
 *
 * @remarks Cursors are valid only for the translation unit they came from, so
 * this is cleared by cxx_dependent_begin_end_resolve() at the end of each one.
 */
static array_t cxx_begin_end_fns = ARRAY_INIT( sizeof( cxx_begin_end_fn ) );

/**
 * All range-based `for` statements seen so far in the translation unit being
 * tidied whose range's type is dependent.
 *
 * @remarks Cleared by cxx_dependent_begin_end_resolve().
 */
static array_t cxx_dep_range_fors = ARRAY_INIT( sizeof( cxx_dep_range_for ) );

/**
 * The (unqualified) names of everything referenced by a dependent call in the
 * translation unit being tidied, e.g., `inner` in `inner( t )` within a
 * template.
 *
 * @remarks Such a call is resolved only when the calling template is
 * instantiated, so it isn't an instantiation that can be seen.  Initialized by
 * cxx_range_for_init() and cleared by cxx_dependent_begin_end_resolve().
 */
static hash_table_t cxx_dep_ref_names;

/**
 * All instantiations of function templates seen so far in the translation unit
 * being tidied.
 *
 * @remarks Cleared by cxx_dependent_begin_end_resolve().
 */
static array_t cxx_fn_templates = ARRAY_INIT( sizeof( cxx_fn_template ) );

////////// inline functions ///////////////////////////////////////////////////

/**
 * Gets whether both `begin()` and `end()` have been found.
 *
 * @param svd The symbols_visitor_data to use.
 * @return Returns `true` only if both have been found.
 */
NODISCARD
static inline bool svd_found_begin_end( symbols_visitor_data const *svd ) {
  return  !clang_Cursor_isNull( svd->cxx_for_range.begin_csr ) &&
          !clang_Cursor_isNull( svd->cxx_for_range.end_csr );
}

/**
 * Helper function for cxx_find_begin_end() that resets the `begin` and `end`
 * cursors of \ref symbols_visitor_data::cxx_for_range "cxx_for_range".
 *
 * @param svd The symbols_visitor_data to use.
 */
static inline void svd_reset_cxx_for_range( symbols_visitor_data *svd ) {
  svd->cxx_for_range.begin_csr = clang_getNullCursor();
  svd->cxx_for_range.end_csr = svd->cxx_for_range.begin_csr;
}

////////// local functions ////////////////////////////////////////////////////

/**
 * Helper function for cxx_find_begin_end_visitor() that gets whether \a
 * new_csr is a better match than \a old_csr: both are non-member functions and
 * the class of \a new_csr's parameter is derived from the class of \a
 * old_csr's parameter, as overload resolution would prefer.
 *
 * @param new_csr The cursor of the new candidate.
 * @param old_csr The cursor of the current candidate.
 * @return Returns `true` only if \a new_csr is a better match.
 *
 * @sa cxx_fbev_is_exact_match()
 */
static bool cxx_fbev_is_better_match( CXCursor new_csr, CXCursor old_csr ) {
  enum CXCursorKind const kind = clang_getCursorKind( new_csr );
  if ( kind != CXCursor_FunctionDecl )
    return false;
  assert( clang_getCursorKind( old_csr ) == CXCursor_FunctionDecl );

  new_csr = tidy_Cursor_getFunctionParamClass( new_csr, 0 );
  old_csr = tidy_Cursor_getFunctionParamClass( old_csr, 0 );

  return tidy_Cursor_isDerivedFrom( new_csr, old_csr );
}

/**
 * Helper function for cxx_find_begin_end_visitor() that gets whether \a
 * func_csr is an exact match for the range's class: either a member function
 * or a non-member function whose parameter's class is the range's class
 * itself, not a base.
 *
 * @param func_csr The cursor of a `begin` or `end` function.
 * @param svd The symbols_visitor_data to use.
 * @return Returns `true` only if it's an exact match.
 *
 * @sa cxx_fbev_is_better_match()
 */
static bool cxx_fbev_is_exact_match( CXCursor func_csr,
                                     symbols_visitor_data const *svd ) {
  enum CXCursorKind const kind = clang_getCursorKind( func_csr );
  if ( kind != CXCursor_FunctionDecl )
    return true;

  CXCursor const param_cls_csr =
    tidy_Cursor_getFunctionParamClass( func_csr, 0 );
  return clang_equalCursors( param_cls_csr, svd->cxx_for_range.cls_csr );
}

/**
 * Helper function for cxx_find_begin_end_members() that recurses into each
 * base class.
 *
 * @param cursor The cursor being visited.
 * @param parent_csr Not used.
 * @param data The symbols_visitor_data to use.
 * @return Returns `CXChildVisit_Break` only if both `begin` and `end` have
 * been found; `CXChildVisit_Continue` otherwise.
 */
static enum
CXChildVisitResult cxx_find_begin_end_base_visitor( CXCursor cursor,
                                                    CXCursor parent_csr,
                                                    CXClientData data ) {
  (void)parent_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_CXXBaseSpecifier )
    goto skip;

  CXCursor const base_csr = tidy_Cursor_getBaseSpecifierClass( cursor );
  if ( tidy_Cursor_isInvalid( base_csr ) )
    goto skip;                          // e.g., "struct S : T" with T a param

  assert( data != NULL );
  symbols_visitor_data *const svd = data;

  if ( cxx_find_begin_end_members( base_csr, svd ) )
    return CXChildVisit_Break;

skip:
  return CXChildVisit_Continue;
}

/**
 * Helper function for cxx_find_begin_end_non_members() that looks for friend
 * `begin(T [const]&)` and `end(T [const]&)` functions among a class's
 * children.
 *
 * @param cursor The cursor being visited.
 * @param parent_csr Not used.
 * @param data The symbols_visitor_data to use.
 * @return Returns `CXChildVisit_Break` only if both `begin` and `end` have been
 * found; `CXChildVisit_Recurse` for a friend declaration;
 * `CXChildVisit_Continue` otherwise.
 */
static enum
CXChildVisitResult cxx_find_begin_end_friend_visitor( CXCursor cursor,
                                                      CXCursor parent_csr,
                                                      CXClientData data ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  switch ( kind ) {
    case CXCursor_FriendDecl:
      return CXChildVisit_Recurse;      // visit the friend's declaration
    case CXCursor_FunctionDecl:
      return cxx_find_begin_end_visitor( cursor, parent_csr, data );
    default:
      return CXChildVisit_Continue;
  } // switch
}

/**
 * Finds the `begin()` and `end()` member functions to be called by a C++
 * range-based `for` statement over an object of the class \a cls_csr.
 *
 * @remarks
 * This looks at the members of \a cls_csr first.  If either function is still
 * missing, it then looks at each base class, recursively, so inherited members
 * are found.
 * @par
 * A member found in a derived class hides the same name in its base classes,
 * as in C++: a base class's `begin()` never replaces one already found in a
 * derived class.  However, `begin()` from a derived class may be paired with
 * `end()` from a base class (or vice versa).
 * @par
 * Only functions whose constness matches that of the range being iterated over
 * are considered.
 * @par
 * Unlike cxx_find_begin_end(), this function does not reset `begin_csr` and
 * `end_csr` on failure so that it can recurse into base classes without
 * discarding what was found in a derived class.
 *
 * @param cls_csr The cursor of the class to look in.
 * @param svd The symbols_visitor_data to use.  If found, \ref
 * symbols_visitor_data::cxx_for_range "cxx_for_range" is updated.
 * @return Returns `true` only if both `begin` and `end` have been found.
 *
 * @sa cxx_find_begin_end_non_members()
 */
NODISCARD
static bool cxx_find_begin_end_members( CXCursor cls_csr,
                                        symbols_visitor_data *svd ) {
  tidy_visitClassChildren( cls_csr, &cxx_find_begin_end_visitor, svd );
  if ( !svd_found_begin_end( svd ) )
    tidy_visitClassChildren( cls_csr, &cxx_find_begin_end_base_visitor, svd );
  return svd_found_begin_end( svd );
}

/**
 * Helper function for cxx_find_begin_end_non_members() that recurses into each
 * base class since ADL considers the friends and namespaces of base classes.
 *
 * @param cursor The cursor being visited.
 * @param parent_csr Not used.
 * @param data The symbols_visitor_data to use.
 * @return Returns `CXChildVisit_Break` only if both `begin` and `end` have been
 * found; `CXChildVisit_Continue` otherwise.
 */
static enum CXChildVisitResult
cxx_find_begin_end_non_member_base_visitor( CXCursor cursor,
                                            CXCursor parent_csr,
                                            CXClientData data ) {
  (void)parent_csr;

  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  if ( kind != CXCursor_CXXBaseSpecifier )
    goto skip;

  CXCursor const base_csr = tidy_Cursor_getBaseSpecifierClass( cursor );
  if ( tidy_Cursor_isInvalid( base_csr ) )
    goto skip;                          // e.g., "struct S : T" with T a param

  assert( data != NULL );
  symbols_visitor_data *const svd = data;

  if ( cxx_find_begin_end_non_members( base_csr, svd ) )
    return CXChildVisit_Break;

skip:
  return CXChildVisit_Continue;
}

/**
 * Finds the non-member `begin(T [const]&)` and `end(T [const]&)` functions to
 * be called by a C++ range-based `for` statement over an object of the class
 * \a cls_csr.
 *
 * @remarks
 * @parblock
 * Like ADL, this looks at, in order:
 *
 *  1. The friends of \a cls_csr.
 *
 *  2. The enclosing scopes of \a cls_csr, from innermost to the translation
 *     unit.
 *
 *  3. The same for each base class, recursively.
 *
 * Friends are searched separately because a friend function defined inside a
 * class has the class, not the enclosing namespace, as its lexical parent, so
 * visiting the namespace's children never finds it.
 *
 * The search stops at the first of these that yields both functions.  A
 * function whose parameter is a base of \a cls_csr is accepted, but one whose
 * parameter is \a cls_csr or a more-derived base is preferred.
 * @endparblock
 *
 * @note Unlike cxx_find_begin_end(), this function does not reset `begin_csr`
 * and `end_csr` on failure so that it can recurse into base classes without
 * discarding what was found so far.
 *
 * @param cls_csr The cursor of the class to look in.
 * @param svd The symbols_visitor_data to use.  If found, \ref
 * symbols_visitor_data::cxx_for_range "cxx_for_range" is updated.
 * @return Returns `true` only if both `begin` and `end` have been found.
 *
 * @sa cxx_find_begin_end_members()
 */
NODISCARD
static bool cxx_find_begin_end_non_members( CXCursor cls_csr,
                                            symbols_visitor_data *svd ) {
  //
  // A friend function defined inside a class is found by ADL, but its lexical
  // parent is the class, not the enclosing namespace, so visiting the
  // namespace's children never sees it.
  //
  tidy_visitClassChildren( cls_csr, &cxx_find_begin_end_friend_visitor, svd );
  if ( svd_found_begin_end( svd ) )
    return true;

  CXCursor scope_csr = clang_getCursorSemanticParent( cls_csr );
  while ( !tidy_Cursor_isInvalid( scope_csr ) ) {
    clang_visitChildren( scope_csr, &cxx_find_begin_end_visitor, svd );
    if ( svd_found_begin_end( svd ) )
      return true;
    enum CXCursorKind const kind = clang_getCursorKind( scope_csr );
    if ( kind == CXCursor_TranslationUnit )
      break;
    scope_csr = clang_getCursorSemanticParent( scope_csr );
  } // while

  tidy_visitClassChildren(
    cls_csr, &cxx_find_begin_end_non_member_base_visitor, svd
  );
  return svd_found_begin_end( svd );
}

/**
 * A helper function for cxx_find_begin_end_friend_visitor(),
 * cxx_find_begin_end_members(), and cxx_find_begin_end_non_members(), that
 * attempts to find `begin()` and `end()` functions used by a range-based `for`
 * statement.
 *
 * @param cursor The cursor being visited.
 * @param parent_csr Not used.
 * @param data The symbols_visitor_data to use.
 * @return Returns either `CXChildVisit_Break` or `CXChildVisit_Continue`.
 */
static enum CXChildVisitResult cxx_find_begin_end_visitor( CXCursor cursor,
                                                           CXCursor parent_csr,
                                                           CXClientData data ) {
  (void)parent_csr;
  assert( data != NULL );
  symbols_visitor_data *const svd = data;

  CXCursor param_cls_csr = clang_getNullCursor();
  if ( !cxx_is_begin_end_signature( cursor, svd->cxx_for_range.is_const,
                                    &param_cls_csr ) ) {
    goto skip;
  }

  //
  // For a non-member function, the parameter's class may be the range's class
  // or one of its bases.
  //
  if ( !clang_Cursor_isNull( param_cls_csr ) &&
       !clang_equalCursors( param_cls_csr, svd->cxx_for_range.cls_csr ) &&
       !tidy_Cursor_isDerivedFrom( svd->cxx_for_range.cls_csr,
                                   param_cls_csr ) ) {
    goto skip;
  }

  CXCursor *csr_ptr;
  int const match = tidy_Cursor_isSpellingEqualToAny( cursor, "begin", "end" );

  switch ( match ) {
    case 0:                             // begin
      csr_ptr = &svd->cxx_for_range.begin_csr;
      break;
    case 1:                             // end
      csr_ptr = &svd->cxx_for_range.end_csr;
      break;
    default:
      csr_ptr = NULL;
      break;
  } // switch

  //
  // Take the first candidate found, but replace it with a later one whose
  // parameter class is more derived since that's what overload resolution
  // would choose.
  //
  if ( csr_ptr != NULL &&
       (clang_Cursor_isNull( *csr_ptr ) ||
        cxx_fbev_is_better_match( cursor, *csr_ptr )) ) {
    *csr_ptr = cursor;
  }

  //
  // Stop only when both are found and neither can be improved upon by an
  // overload with an exact match for the range's class.
  //
  if ( svd_found_begin_end( svd ) &&
       cxx_fbev_is_exact_match( svd->cxx_for_range.begin_csr, svd ) &&
       cxx_fbev_is_exact_match( svd->cxx_for_range.end_csr, svd ) ) {
    return CXChildVisit_Break;
  }

skip:
  return CXChildVisit_Continue;
}

/**
 * Gets whether every instantiation of the function template \a fn_tmpl_sym in
 * the translation unit being tidied is one that was seen.
 *
 * @remarks
 * @parblock
 * An instantiation can be missed if the template is called:
 *
 *  + By a dependent call in another template, e.g., `inner( t )`, since the
 *    call is resolved only when that template is instantiated.
 *
 *  + By ADL from a template in a standard header.
 *
 * @endparblock
 *
 * @param fn_tmpl_sym The function template's symbol.
 * @return Returns `true` only if every instantiation was seen.
 */
NODISCARD
static bool cxx_fn_tmpl_instances_visible( tidy_symbol const *fn_tmpl_sym ) {
  assert( fn_tmpl_sym != NULL );

  char const *const unqual_fn_name = cxx_unqual_name( fn_tmpl_sym->name );
  if ( cxx_dep_ref_names.size > 0 &&
       ht_table_find( &cxx_dep_ref_names, unqual_fn_name ) != NULL ) {
    return false;
  }
  if ( cxx_adl_name_set.size > 0 &&
       ht_table_find( &cxx_adl_name_set, unqual_fn_name ) != NULL ) {
    return false;
  }

  return true;
}

/**
 * Checks whether \a cursor has the signature of a `begin()` or `end()`
 * function called by a range-based `for` statement: either a member function
 * taking no arguments, or a non-member function taking one reference to a
 * class.
 *
 * @param cursor The cursor of the function.
 * @param is_const Whether the range being iterated over is `const`.
 * @param param_cls_csr If not NULL and \a cursor is a non-member function,
 * receives the cursor of the parameter's class.
 * @return Returns `true` only if the signature matches.
 */
NODISCARD
static bool cxx_is_begin_end_signature( CXCursor cursor, bool is_const,
                                        CXCursor *param_cls_csr ) {
  enum CXCursorKind const kind = clang_getCursorKind( cursor );
  int const num_args = clang_Cursor_getNumArguments( cursor );

  switch ( kind ) {
    case CXCursor_CXXMethod:            // func() [const]
      return num_args == 0 && clang_CXXMethod_isConst( cursor ) == is_const;

    case CXCursor_FunctionDecl:         // func( T [const]& )
      if ( num_args != 1 )
        return false;
      CXCursor const arg_csr = clang_Cursor_getArgument( cursor, 0 );
      CXType const param_type = clang_getCursorType( arg_csr );
      if ( !tidy_Type_isReference( param_type ) )
        return false;

      CXType const non_ref_type = clang_getNonReferenceType( param_type );
      CXType const canon_type = clang_getCanonicalType( non_ref_type );
      bool const is_param_const =
        clang_isConstQualifiedType( non_ref_type ) ||
        clang_isConstQualifiedType( canon_type );
      if ( is_param_const != is_const )
        return false;

      CXCursor const cls_csr = tidy_Cursor_getFunctionParamClass( cursor, 0 );
      if ( clang_Cursor_isNull( cls_csr ) )
        return false;                   // parameter isn't a class
      if ( param_cls_csr != NULL )
        *param_cls_csr = cls_csr;
      return true;

    default:
      return false;
  } // switch
}

/**
 * Adds references from the current symbol to the `begin()` and `end()`
 * functions called by a range-based `for` statement on an object of \a type.
 *
 * @param type The type of the range, e.g., of an instantiated parameter.
 * @param svd The symbols_visitor_data to use.
 */
static void cxx_range_for_add_refs( CXType type, symbols_visitor_data *svd ) {
  CXType range_type = clang_getCanonicalType( type );
  range_type = clang_getNonReferenceType( range_type );
  bool const is_range_const = clang_isConstQualifiedType( range_type );

  CXCursor cls_csr = clang_getTypeDeclaration( range_type );
  if ( !tidy_Cursor_isClassDecl( cls_csr ) )
    return;                             // not a class, e.g., an array
  cls_csr = clang_getCanonicalCursor( cls_csr );

  svd_cxx_for_range const prev_svd_cxx_for_range = svd->cxx_for_range;
  svd->cxx_for_range = (svd_cxx_for_range){
    .cls_csr = cls_csr,
    .begin_csr = clang_getNullCursor(),
    .end_csr = clang_getNullCursor(),
    .is_const = is_range_const
  };

  if ( cxx_find_begin_end( cls_csr, svd ) ) {
    cursor_add_ref( svd->cxx_for_range.begin_csr, svd );
    cursor_add_ref( svd->cxx_for_range.end_csr, svd );
  }

  svd->cxx_for_range = prev_svd_cxx_for_range;
}

/**
 * Adds references for a dependent range-based `for` statement from every
 * instantiation of its function template that was seen.
 *
 * @param rf The range-based `for` statement.  Its \ref
 * cxx_dep_range_for::fn_tmpl_sym "fn_tmpl_sym" must not be NULL.
 * @param svd The symbols_visitor_data to use.
 * @return Returns `true` only if there was at least one instantiation and the
 * range's type was resolved for all of them.
 */
NODISCARD
static bool cxx_range_for_add_instance_refs( cxx_dep_range_for const *rf,
                                             symbols_visitor_data *svd ) {
  assert( rf != NULL );
  assert( rf->fn_tmpl_sym != NULL );

  bool found = false;

  for ( size_t i = 0; i < cxx_fn_templates.len; ++i ) {
    cxx_fn_template const *const ft = array_at_nc( &cxx_fn_templates, i );
    if ( ft->tmpl_sym != rf->fn_tmpl_sym )
      continue;

    CXCursor const param_csr = clang_Cursor_getArgument(
      ft->spec_csr, STATIC_CAST( unsigned, rf->param_idx )
    );
    if ( tidy_Cursor_isInvalid( param_csr ) )
      return false;                     // e.g., a parameter pack

    found = true;
    CXType const param_type = clang_getCursorType( param_csr );
    cxx_range_for_add_refs( param_type, svd );
  } // for

  return found;
}

/**
 * Cleans-up all the data for range-based `for` statements.
 */
static void cxx_range_for_cleanup( void ) {
  // LCOV_EXCL_START
  if ( IS_VERBOSE( STATISTICS ) && cxx_dep_ref_names.size > 0 )
    verbose_print_statistics( &stats_print );
  // LCOV_EXCL_STOP

  array_cleanup( &cxx_begin_end_fns, /*free_fn=*/NULL );
  array_cleanup( &cxx_dep_range_fors, /*free_fn=*/NULL );
  ht_table_cleanup( &cxx_dep_ref_names, /*free_fn=*/NULL );
  array_cleanup( &cxx_fn_templates, /*free_fn=*/NULL );
}

/**
 * Gets whether \a range_expr_csr is just a reference to a parameter of a
 * function template; if so, gets the function template and the parameter's
 * index.
 *
 * @param range_expr_csr The range expression of a range-based `for` statement.
 * @param svd The symbols_visitor_data to use.
 * @param rv_tmpl_sym If the function returns `true`, receives the function
 * template's symbol.
 * @param rv_param_idx If the function returns `true`, receives the parameter's
 * zero-based index.
 * @return Returns `true` only if \a range_expr_csr is such a reference.
 */
NODISCARD
static bool cxx_range_for_param_get( CXCursor range_expr_csr,
                                     symbols_visitor_data *svd,
                                     tidy_symbol **rv_tmpl_sym,
                                     int *rv_param_idx ) {
  enum CXCursorKind kind;

  // See through implicit conversions.
  for (;;) {
    kind = clang_getCursorKind( range_expr_csr );
    if ( kind != CXCursor_UnexposedExpr )
      break;
    CXCursor const child_csr = tidy_Cursor_getFirstExprChild( range_expr_csr );
    if ( unlikely( clang_Cursor_isNull( child_csr ) ) )
      return false;                     // LCOV_EXCL_LINE
    range_expr_csr = child_csr;
  } // for

  kind = clang_getCursorKind( range_expr_csr );
  if ( kind != CXCursor_DeclRefExpr )
    return false;

  CXCursor const param_csr = clang_getCursorReferenced( range_expr_csr );
  kind = clang_getCursorKind( param_csr );
  if ( kind != CXCursor_ParmDecl )
    return false;

  CXCursor const fn_csr = clang_getCursorSemanticParent( param_csr );
  kind = clang_getCursorKind( fn_csr );
  if ( kind != CXCursor_FunctionTemplate )
    return false;

  int const param_idx = tidy_Cursor_getFunctionParamIndex( fn_csr, param_csr );
  if ( unlikely( param_idx == -1 ) )
    return false;                       // LCOV_EXCL_LINE

  tidy_symbol *const fn_tmpl_sym = symbol_add( fn_csr, svd );
  if ( fn_tmpl_sym == NULL )
    return false;

  assert( rv_tmpl_sym != NULL );
  assert( rv_param_idx != NULL );

  *rv_tmpl_sym = fn_tmpl_sym;
  *rv_param_idx = param_idx;
  return true;
}

// LCOV_EXCL_START
/**
 * Prints statistics if requested.
 *
 * @param vsc The verbose_stat_ctx to use.
 */
static void stats_print( verbose_stat_ctx *vsc ) {
  verbose_statf( vsc, "dependent reference name set:\n" );
  verbose_statf( vsc,
    "drn-load-factor = " TIDY_STAT_LF_FMT "\n",
    ht_table_load_factor( &cxx_dep_ref_names )
  );
  verbose_statf( vsc, "drn-size = %u\n", cxx_dep_ref_names.size );
}
// LCOV_EXCL_STOP

////////// extern functions ///////////////////////////////////////////////////

void cxx_begin_end_fn_record( CXCursor fn_csr ) {
  if ( tidy_Cursor_isSpellingEqualToAny( fn_csr, "begin", "end" ) == -1 )
    return;

  for ( unsigned i = 0; i < 2; ++i ) {
    bool const is_const = i == 1;
    if ( cxx_is_begin_end_signature( fn_csr, is_const,
                                     /*param_cls_csr=*/NULL ) ) {
      cxx_begin_end_fn *const fn = array_push_back( &cxx_begin_end_fns );
      *fn = (cxx_begin_end_fn){ .fn_csr = fn_csr, .is_const = is_const };
      return;
    }
  } // for
}

void cxx_dependent_begin_end_resolve( symbols_visitor_data *svd ) {
  assert( svd != NULL );
  assert( svd->source->lang == CXLanguage_CPlusPlus );

  tidy_symbol *const prev_curr_sym = svd->curr_sym;

  for ( size_t i = 0; i < cxx_dep_range_fors.len; ++i ) {
    cxx_dep_range_for const *const rf = array_at_nc( &cxx_dep_range_fors, i );
    svd->curr_sym = rf->from_sym;

    //
    // If the range is a parameter of a function template whose every
    // instantiation was seen, the instantiated parameter types are the actual
    // range types, so look up only the begin() and end() that they have.
    //
    if ( rf->fn_tmpl_sym != NULL &&
         cxx_fn_tmpl_instances_visible( rf->fn_tmpl_sym ) &&
         cxx_range_for_add_instance_refs( rf, svd ) ) {
      continue;
    }

    //
    // Otherwise, the range's type can't be determined, so conservatively
    // reference every begin() and end() that has the signature of one that
    // could be called.
    //
    for ( size_t j = 0; j < cxx_begin_end_fns.len; ++j ) {
      cxx_begin_end_fn const *const fn = array_at_nc( &cxx_begin_end_fns, j );
      if ( rf->maybe_const || fn->is_const == rf->is_const )
        cursor_add_ref( fn->fn_csr, svd );
    } // for
  } // for

  svd->curr_sym = prev_curr_sym;

  // Cursors are invalid once this translation unit is disposed of.
  array_clear( &cxx_dep_range_fors, /*free_fn=*/NULL );
  array_clear( &cxx_begin_end_fns, /*free_fn=*/NULL );
  array_clear( &cxx_fn_templates, /*free_fn=*/NULL );
  ht_table_clear( &cxx_dep_ref_names, /*free_fn=*/NULL );
}

void cxx_dependent_range_for_record( CXCursor range_expr, bool is_const,
                                     bool maybe_const,
                                     symbols_visitor_data *svd ) {
  assert( svd != NULL );
  assert( svd->source->lang == CXLanguage_CPlusPlus );

  cxx_dep_range_for *const rf = array_push_back( &cxx_dep_range_fors );
  *rf = (cxx_dep_range_for){
    .from_sym = svd->curr_sym,
    .param_idx = -1,
    .is_const = is_const,
    .maybe_const = maybe_const
  };
  if ( !cxx_range_for_param_get( range_expr, svd, &rf->fn_tmpl_sym,
                                 &rf->param_idx ) ) {
    rf->fn_tmpl_sym = NULL;
  }
}

void cxx_dependent_ref_record( CXCursor overloaded_csr ) {
  CXString const    name_cxs = clang_getCursorSpelling( overloaded_csr );
  char const *const name = clang_getCString( name_cxs );
  if ( !null_or_empty( name ) ) {
    ht_table_insert(
      &cxx_dep_ref_names, CONST_CAST( char*, name ), strlen( name ) + 1/*'\0'*/
    );
  }
  clang_disposeString( name_cxs );
}

bool cxx_find_begin_end( CXCursor cls_csr, symbols_visitor_data *svd ) {
  if ( cxx_find_begin_end_members( cls_csr, svd ) )
    return true;
  svd_reset_cxx_for_range( svd );

  if ( cxx_find_begin_end_non_members( cls_csr, svd ) )
    return true;
  svd_reset_cxx_for_range( svd );

  return false;
}

void cxx_fn_template_record( CXCursor ref_csr, tidy_symbol *fn_tmpl_sym ) {
  assert( fn_tmpl_sym != NULL );

  enum CXCursorKind const kind = clang_getCursorKind( ref_csr );
  if ( kind != CXCursor_FunctionDecl )
    return;
  if ( clang_Cursor_getNumTemplateArguments( ref_csr ) <= 0 )
    return;                             // not a template specialization

  cxx_fn_template *last = array_back( &cxx_fn_templates );
  if ( last != NULL && last->tmpl_sym == fn_tmpl_sym &&
       clang_equalCursors( last->spec_csr, ref_csr ) ) {
    return;                           // a call and its callee: same one
  }

  last = array_push_back( &cxx_fn_templates );
  *last = (cxx_fn_template){ .tmpl_sym = fn_tmpl_sym, .spec_csr = ref_csr };
}

void cxx_range_for_init( void ) {
  ASSERT_RUN_ONCE();
  ht_table_init(
    &cxx_dep_ref_names, HT_DINT, 2.0, 256,
    POINTER_CAST( ht_cmp_fn_t, &strcmp ),
    POINTER_CAST( ht_hash_fn_t, &fnv1a_str )
  );
  ATEXIT( &cxx_range_for_cleanup );
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
