/*
**      symbol-tidy -- Symbol tidier
**      src/clang_util.h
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

#ifndef tidy_clang_util_h
#define tidy_clang_util_h

/**
 * @file
 * Declares utility functions for libclang.
 */

// local
#include "pjl_config.h"
#include "fnv1a.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <stdbool.h>
#include <stddef.h>
#include <string.h>                     /* for memcmp(3) */

/// @endcond

/**
 * @defgroup clang-util-group libclang Utility Functions
 * Utility functions for libclang.
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct tidy_ConstructorInfo tidy_ConstructorInfo;

////////// structs ////////////////////////////////////////////////////////////

/**
 * Information returned by tidy_Cursor_getConstructorInfo().
 */
struct tidy_ConstructorInfo {
  CXCursor  def_ctor_csr;               ///< The default constructor, if any.
  bool      has_other_ctors;            ///< True if other constructors exist.
};

////////// extern functions ///////////////////////////////////////////////////

/**
 * Gets whether a constructor explicitly calls a constructor of a base class.
 *
 * @param ctor_csr The constructor.
 * @param base_cls_csr The base class.
 * @return Returns `true` only if the constructor explicitly calls a
 * constructor of a base class.
 */
NODISCARD
bool tidy_Cursor_callsBaseConstructor( CXCursor ctor_csr,
                                       CXCursor base_cls_csr );

/**
 * Gets the cursor for the class that a `CXXBaseSpecifier` cursor specifies,
 * seeing through type aliases and alias templates.
 *
 * @param spec_csr A `CXCursor_CXXBaseSpecifier` kind of cursor.
 * @return Returns the cursor for the base class specified by \a spec_csr or a
 * null cursor if it isn't a class.
 */
NODISCARD
CXCursor tidy_Cursor_getBaseSpecifierClass( CXCursor spec_csr );

/**
 * Gets whether \a cursor has a constructor, either directly, or indirectly
 * inherited from a base class.
 *
 * @param cursor The cursor to check.
 * @param ctor_info The tidy_ConstructorInfo to receive information about
 * constructors, if any.
 * @return Returns `true` only if \a cursor has at least one constructor.
 */
NODISCARD
bool tidy_Cursor_getConstructorInfo( CXCursor cursor,
                                     tidy_ConstructorInfo *ctor_info );

/**
 * Gets the default constructor of a class, if any.
 *
 * @param cls_csr The cursor for the class to get the default constructor of.
 * @return Returns the cursor for the default constructor, if any.
 */
NODISCARD
CXCursor tidy_Cursor_getDefaultConstructor( CXCursor cls_csr );

/**
 * Gets the destructor of a class, if any.
 *
 * @param cls_csr The cursor for the class to get the destructor of.
 * @return Returns the cursor for the destructor, if any.
 */
NODISCARD
CXCursor tidy_Cursor_getDestructor( CXCursor cls_csr );

/**
 * For C++ only, gets the cursor that initializes \a field_csr, either an
 * expression or a constructor.
 *
 * @param field_csr The cursor to get the initializer of.
 * @return Returns the initializer of \a field_csr or the null cursor if none.
 */
NODISCARD
CXCursor tidy_Cursor_getFieldInitializer( CXCursor field_csr );

/**
 * Gets the first expression child cursor of \a cursor, if any.
 *
 * @param cursor The cursor to get the first expression child cursor of, if
 * any.
 * @return Returns the first child expression cursor of \a cursor, or the null
 * cursor if none.
 */
NODISCARD
CXCursor tidy_Cursor_getFirstExprChild( CXCursor cursor );

/**
 * Gets the class of the type of a function's parameter, ignoring references
 * and cv-qualifiers.
 *
 * @note Pointers are not looked through.
 *
 * @param func_csr The function's cursor.
 * @param param_idx The zero-based index of the parameter.
 * @return Returns the canonical cursor for the parameter's class, or a null
 * cursor if \a func_csr has no such parameter or its type isn't a class.
 */
NODISCARD
CXCursor tidy_Cursor_getFunctionParamClass( CXCursor func_csr,
                                            unsigned param_idx );

/**
 * Gets the zero-based index of parameter \a param_csr of \a fn_csr.
 *
 * @param func_csr The function's cursor.
 * @param param_csr The parameter's cursor.
 * @return Returns the zero-based index of the parameter or -1 if not found.
 */
NODISCARD
int tidy_Cursor_getFunctionParamIndex( CXCursor func_csr, CXCursor param_csr );

/**
 * Gets the base class constructor that a derived class inherited via a `using`
 * declaration.
 *
 * @par Example
 * @parblock
 * Given something like:
 *
 *      struct Base {
 *        Base( int );
 *      };
 *
 *      struct Derived : Base {
 *        using Base::Base;
 *      };
 *
 *      Derived d{ 42 };
 *
 * the constructor that libclang says `d` references isn't `Base::Base(int)`:
 * it's a constructor that clang synthesises in `Derived`.  It's located at the
 * `using` declaration, has `Derived` as its semantic parent, is named for
 * `Base`, and is never defined.  This function maps such a cursor back to the
 * real constructor declared in `Base`.
 * @endparblock
 *
 * @param cursor The cursor to check.
 * @return Returns the base class constructor only if \a cursor is a
 * constructor inherited via a `using` declaration; otherwise returns the null
 * cursor, including when \a cursor isn't a constructor at all.
 *
 * @sa tidy_Cursor_getConstructorInfo()
 */
NODISCARD
CXCursor tidy_Cursor_getInheritedConstructor( CXCursor cursor );

/**
 * Maps a template parameter of an out-of-line member of a class template to
 * the corresponding parameter of the class template itself.
 *
 * @par Example
 * @parblock
 * Given:
 *
 *      template<typename T>
 *      struct S {
 *        void f();
 *      };
 *
 *      template<typename X>
 *      void S<X>::f() {
 *        X x;
 *      }
 *
 * `X` is mapped to `T`.
 * @endparblock
 *
 * @param param_csr The cursor of an orphan template parameter of \a
 * ool_mbr_csr.
 * @param ool_mbr_csr The cursor of the out-of-line member.
 * @return Returns the cursor of the corresponding parameter or the null cursor
 * if none.
 */
NODISCARD
CXCursor tidy_Cursor_getPrimaryTemplateParam( CXCursor param_csr,
                                              CXCursor ool_mbr_csr );

/**
 * Given a cursor for a class, class data member, class member function,
 * enumeration, enumeration constant for a scoped enumeration, structure,
 * structure member, union, union member, or namespace, gets its fully scoped
 * "display" name that includes template parameters (if any).
 *
 * @param cursor The cursor for a symbol.
 * @return Returns the fully scoped name.
 *
 * @note The caller is responsible for freeing the returned string.
 *
 * @sa tidy_Cursor_getScopedSpelling()
 */
NODISCARD
char* tidy_Cursor_getScopedDisplayName( CXCursor cursor );

/**
 * Given a cursor for a class, class data member, class member function,
 * enumeration, enumeration constant for a scoped enumeration, structure,
 * structure member, union, union member, or namespace, gets its fully scoped
 * "spelling" name that does _not_ include template parameters (if any).
 *
 * @param cursor The cursor for a symbol.
 * @return Returns the fully scoped name.
 *
 * @note The caller is responsible for freeing the returned string.
 *
 * @sa tidy_Cursor_getScopedDisplayName()
 */
NODISCARD
char* tidy_Cursor_getScopedSpelling( CXCursor cursor );

/**
 * Gets the cursor for a template's i-th template parameter.
 *
 * @param tmpl_csr The template cursor to get the i-th parameter of.
 * @param index The zero-based parameter index.
 * @return Returns said cursor or the null cursor if there is no i-th
 * parameter or it's not a template.
 */
NODISCARD
CXCursor tidy_Cursor_getTemplateParamIndex( CXCursor tmpl_csr, unsigned index );

/**
 * Gets the cursor for the underlying type of \a cursor by stripping arrays and
 * references from the type.
 *
 * @param cursor The cursor to get the type cursor for.
 * @return Returns the cursor for the underlying type of \a cursor or an
 * invalid cursor.
 */
NODISCARD
CXCursor tidy_Cursor_getUnderlyingTypeDecl( CXCursor cursor );

/**
 * Gets whether \a cursor has any attributes, e.g., `[[noreturn]]` or
 * `__attribute__`.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor has an attribute.
 *
 * @sa tidy_Cursor_hasMaybeUnusedAttr()
 */
NODISCARD
bool tidy_Cursor_hasAnyAttr( CXCursor cursor );

/**
 * Gets whether \a cursor has a `[[maybe_unused]]` (or equivalent) attribute.
 *
 * @param cursor The cursor to theck.
 * @return Returns `true` only if \a cursor has a `[[maybe_unused]]` (or
 * equivalent) attribute.
 *
 * @sa tidy_Cursor_hasAnyAttr()
 */
NODISCARD
bool tidy_Cursor_hasMaybeUnusedAttr( CXCursor cursor );

/**
 * Gets whether \a cursor is, or is nested at any depth within, an anonymous
 * structure, union, or class.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is within an anonymous class.
 *
 * @sa tidy_Cursor_inBlockScope()
 * @sa tidy_Cursor_inFileScope()
 * @sa tidy_Cursor_inFunctionScope()
 * @sa tidy_Cursor_inLinkageSpec()
 * @sa tidy_Cursor_inMacro()
 */
NODISCARD
bool tidy_Cursor_inAnonymousClass( CXCursor cursor );

/**
 * Gets whether \a cursor is within a block.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is within a block.
 *
 * @sa tidy_Cursor_inAnonymousClass()
 * @sa tidy_Cursor_inFileScope()
 * @sa tidy_Cursor_inFunctionScope()
 * @sa tidy_Cursor_inLinkageSpec()
 * @sa tidy_Cursor_inMacro()
 */
NODISCARD
bool tidy_Cursor_inBlockScope( CXCursor cursor );

/**
 * Gets whether \a cursor is lexically at file or namespace scope, i.e., not a
 * class member, friend, or block-scope declaration.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is at file or namespace scope.
 *
 * @sa tidy_Cursor_inAnonymousClass()
 * @sa tidy_Cursor_inBlockScope()
 * @sa tidy_Cursor_inFunctionScope()
 * @sa tidy_Cursor_inLinkageSpec()
 * @sa tidy_Cursor_inMacro()
 */
NODISCARD
bool tidy_Cursor_inFileScope( CXCursor cursor );

/**
 * Gets whether \a cursor is within a function.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is within a function.
 *
 * @sa tidy_Cursor_inAnonymousClass()
 * @sa tidy_Cursor_inBlockScope()
 * @sa tidy_Cursor_inFileScope()
 * @sa tidy_Cursor_inLinkageSpec()
 * @sa tidy_Cursor_inMacro()
 */
NODISCARD
bool tidy_Cursor_inFunctionScope( CXCursor cursor );

/**
 * Gets whether \a csr is lexically inside a linkage specification, e.g.,
 * `extern "C"`.
 *
 * @remarks Namespaces are looked through.  The language of the linkage
 * specification isn't inspected.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a csr is lexically inside a linkage
 * specification.
 *
 * @sa tidy_Cursor_inAnonymousClass()
 * @sa tidy_Cursor_inBlockScope()
 * @sa tidy_Cursor_inFileScope()
 * @sa tidy_Cursor_inFunctionScope()
 * @sa tidy_Cursor_inMacro()
 */
NODISCARD
bool tidy_Cursor_inLinkageSpec( CXCursor cursor );

/**
 * Gets whether \a cursor was written by a macro expansion.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor's spelling and expansion locations
 * differ.
 *
 * @sa tidy_Cursor_inAnonymousClass()
 * @sa tidy_Cursor_inBlockScope()
 * @sa tidy_Cursor_inFileScope()
 * @sa tidy_Cursor_inFunctionScope()
 * @sa tidy_Cursor_inLinkageSpec()
 */
NODISCARD
bool tidy_Cursor_inMacro( CXCursor cursor );

/**
 * Gets whether \a cursor is a class, class template, structure, or union.
 *
 * @remarks This function is a subset of tidy_Cursor_isEnclosingScope().
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is a class, class template,
 * structure, or union declaration.
 *
 * @sa tidy_Cursor_isClassFunction()
 * @sa tidy_Cursor_isEnclosingScope()
 * @sa tidy_Cursor_isScopeDecl()
 */
NODISCARD
bool tidy_Cursor_isClassDecl( CXCursor cursor );

/**
 * Gets whether \a cursor is a constructor, conversion function, destructor,
 * member function, or template member function.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is a constructor, conversion
 * function, destructor, member function, or template member function.
 *
 * @sa tidy_Cursor_isClassDecl()
 */
NODISCARD
bool tidy_Cursor_isClassFunction( CXCursor cursor );

/**
 * Gets whether \a base_csr is a direct or indirect base class of \a cls_csr.
 *
 * @param cls_csr The class's cursor.
 * @param base_csr The (canonical) cursor of the candidate base class.
 * @return Returns `true` only if \a base_csr is a base class of \a cls_csr.
 */
NODISCARD
bool tidy_Cursor_isDerivedFrom( CXCursor cls_csr, CXCursor base_csr );

/**
 * Gets whether \a cursor is something that provides an enclosing scope for
 * other symbols, i.e., a class, class template, structure, union, constructor,
 * conversion operator, destructor, function, function template, member
 * function, or namespace.
 *
 * @remarks This function is a superset of tidy_Cursor_isClassDecl().
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is an enclosing scope.
 *
 * @sa tidy_Cursor_isClassDecl()
 * @sa tidy_Cursor_isScopeDecl()
 */
NODISCARD
bool tidy_Cursor_isEnclosingScope( CXCursor cursor );

/**
 * Gets whether \a cursor is an external, global function.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is an external, global function.
 */
NODISCARD
bool tidy_Cursor_isExternalGlobalFunction( CXCursor cursor );

/**
 * Gets whether \a cursor has external linkage.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor has external linkage.
 */
NODISCARD
inline bool tidy_Cursor_isExternalLinkage( CXCursor cursor ) {
  return clang_getCursorLinkage( cursor ) == CXLinkage_External;
}

/**
 * Gets whether \a cursor is for a symbol that can be forward declared.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is for a symbol that can be forward
 * declared.
 */
NODISCARD
bool tidy_Cursor_isForwardDeclarable( CXCursor cursor );

/**
 * Gets whether \a cursor is an implicitly declared member (e.g., a default
 * constructor, copy/move constructor, destructor, or assignment operator that
 * the compiler generated).
 *
 * @remarks Libclang doesn't say directly, but an implicitly declared member's
 * location is that of its class that an explicit member's can't be.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is an implicitly declared member.
 */
NODISCARD
bool tidy_Cursor_isImplicitMember( CXCursor cursor );

/**
 * Gets whether \a cursor is in a system header.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is in a system header.
 */
NODISCARD
inline bool tidy_Cursor_isInSystemHeader( CXCursor cursor ) {
  CXSourceLocation const sloc = clang_getCursorLocation( cursor );
  return clang_Location_isInSystemHeader( sloc );
}

/**
 * Gets whether \a cursor is either null or invalid.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is either null or invalid.
 */
NODISCARD
inline bool tidy_Cursor_isInvalid( CXCursor cursor ) {
  return clang_Cursor_isNull( cursor ) || clang_isInvalid( cursor.kind );
}

/**
 * Gets whether \a cursor is a local (within a function) variable declaration.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is a local variable declaration.
 */
NODISCARD
bool tidy_Cursor_isLocalVarDecl( CXCursor cursor );

/**
 * Gets whether \a cursor is an "orphan" template parameter, i.e., one whose
 * semantic parent isn't the template that declares it.
 *
 * @par Example
 * @parblock
 * Given:
 *
 *      template<typename T>
 *      struct S {
 *        void f();
 *      };
 *
 *      template<typename X>
 *      void S<X>::f() {
 *        X x;
 *      }
 *
 * `X` is a template parameter of an out-of-line member of a class template
 * that has a semantic parent of the translation unit (or enclosing namespace,
 * if any), rather than of `S` or `f`.
 * @endparblock
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is an orphan template parameter.
 *
 * @sa tidy_Cursor_isTemplateParam()
 */
NODISCARD
bool tidy_Cursor_isOrphanTemplateParam( CXCursor cursor );

/**
 * Gets whether \a cursor has a name that is reserved in \a lang.
 *
 * @remarks A name is reserved if it matches any of these patterns:
 *
 *      _*          // C: external only; C++: global namespace only.
 *      _[A-Z_]*    // Both C and C++.
 *      *__*        // C++ only.
 *
 * @param cursor The cursor to check
 * @param lang The language to use.
 * @return Returns `true` only if \a cursor has a name that is reserved in \a
 * lang.
 *
 * @note We can't use `clang_getCursorLanguage()` on \a cursor because libclang
 * doesn't initially set what it thinks the current language is until it
 * encounters something language-specific.
 */
NODISCARD
bool tidy_Cursor_isReservedName( CXCursor cursor, enum CXLanguageKind lang );

/**
 * Gets whether the spelling of \a cursor equals \a value.
 *
 * @param cursor The cursor to compare.
 * @param value The value to compare against.
 * @return Returns `true` only if the spelling of \a cursor equals \a value.
 *
 * @sa #tidy_Cursor_isSpellingEqualToAny()
 * @sa tidy_Token_isSpellingEqualTo()
 */
NODISCARD
bool tidy_Cursor_isSpellingEqualTo( CXCursor cursor, char const *value );

/**
 * Gets whether the spelling of \a CURSOR equals any one of a set of values.
 *
 * @param CURSOR The cursor to compare.
 * @param ... A comma separated list of values to compare against.  It is
 * implicitly NULL terminated.
 * @return Returns the index of the matched value or -1 for none.
 *
 * @sa tidy_Cursor_isSpellingEqualTo()
 * @sa #tidy_Token_isSpellingEqualToAny()
 */
#define tidy_Cursor_isSpellingEqualToAny(CURSOR,...)  \
  tidy_Cursor_isSpellingEqualToAny_impl( (CURSOR),    \
                                         (char const*[]){ __VA_ARGS__, NULL } )

/**
 * Gets whether the spelling of \a cursor equals any one of \a values.
 *
 * @note This function isn't normally called directly; use the
 * #tidy_Cursor_isSpellingEqualToAny() macro instead.
 *
 * @param cursor The cursor to compare.
 * @param values The NULL terminated array of values to compare against.
 * @return Returns the index of the matched value or -1 for none.
 *
 * @sa tidy_Cursor_isSpellingEqualTo()
 */
NODISCARD
int tidy_Cursor_isSpellingEqualToAny_impl( CXCursor cursor,
                                           char const *values[static 1] );

/**
 * Gets whether \a cursor is a template parameter.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is a template parameter.
 *
 * @sa tidy_Cursor_isOrphanTemplateParam()
 */
NODISCARD
bool tidy_Cursor_isTemplateParam( CXCursor cursor );

/**
 * Gets whether \a dec_csr, a redeclaration of the function whose first
 * declaration is \a canon_csr, changes whether the function is an inline or
 * external definition.
 *
 * @remarks In C, if every declaration in a translation unit has `inline`
 * without `extern`, the function is only an inline definition; if any
 * declaration omits `inline` or has `extern`, the translation unit provides
 * the external definition.  Hence, such a redeclaration isn't redundant.
 *
 * @param dec_csr The redeclaration's cursor.
 * @param canon_csr The cursor of the first declaration.
 * @return Returns `true` only if \a dec_csr affects inline-ness.
 */
NODISCARD
bool tidy_Cursor_redeclarationAffectsInline( CXCursor dec_csr,
                                             CXCursor canon_csr );

/**
 * Similar to `clang_getCursorSpelling()` except the spelling is duplicated.
 *
 * @param cursor The cursor to get the spelling of.
 * @return Returns a copy of \a cursor's spelling or NULL if \a cursor is
 * either invalid or it's spelling is empty.
 *
 * @note The caller is responsible for freeing the returned string.
 */
NODISCARD
char* tidy_dupCursorSpelling( CXCursor cursor );

/**
 * Gets the real path of \a file.
 *
 * @param file The file to get the real path of.
 * @return Returns the string containing the real path of \a file.  The caller
 * _must_ call `clang_disposeString()` on it.
 */
NODISCARD
CXString tidy_File_getRealPathName( CXFile file );

/**
 * Compares two CXFileUniqueID objects.
 *
 * @param i_id The first CXFileUniqueID.
 * @param j_id The second CXFileUniqueID.
 * @return Returns a number less than 0, 0, or greater than 0 if \a i_id is
 * less than, equal to, or greater than \a j_id, respectively.
 */
NODISCARD
inline int tidy_FileUniqueID_cmp( CXFileUniqueID const *i_id,
                                  CXFileUniqueID const *j_id ) {
  return memcmp( i_id->data, j_id->data, sizeof( i_id->data ) );
}

/**
 * Calculates tha hash of \a fuid.
 *
 * @param fuid The CXFileUniqueID to hash.
 * @return Returns said hash.
 */
NODISCARD
fnv1a_t tidy_FileUniqueID_hash( CXFileUniqueID const *fuid );

/**
 * Attempts to get the cursor for the identifier having \a name within \a
 * scope_csr.
 *
 * @param name The name to get the cursor for.
 * @param scope_csr The scope to look in.
 * @return Returns said cursor or an invalid cursor if not found.
 *
 * @sa tidy_getCursorByNameToken()
 */
NODISCARD
CXCursor tidy_getCursorByName( char const *name, CXCursor scope_csr );

/**
 * Similar to `clang_getCursorExtent()` except that it works better when macros
 * are involved.
 *
 * @par Example
 * @parblock
 * Given something like:
 *
 *      #include <stdalign.h>           // alignas
 *      #include <stddef.h>             // max_align_t
 *
 *      struct rb_node {
 *        // ...
 *        alignas( max_align_t ) char data[];
 *      };
 *
 * where `alignas` is a macro defined in `stdalign.h`, libclang never visits
 * the macro.  Furthermore, attempting to tokenize the extent of the FieldDecl
 * using clang_getCursorExtent() does _not_ return any tokens because libclang
 * can't tokenize a contiguous range across file boundaries (`alignas` is in
 * `stdalign.h` and the rest is in the file being tidied).
 *
 * However, _this_ function can do such a tokenization.
 * @endparblock
 *
 * @param cursor The cursor to get the source range for.
 * @return Returns said source range.
 */
NODISCARD
CXSourceRange tidy_getCursorExtent( CXCursor cursor );

/**
 * Calls `clang_getCursorLocation()` and returns only the file.
 *
 * @param cursor The cursor to use.
 * @return Returns the file \a cursor is in, if any.
 *
 * @sa tidy_getLocation_File()
 */
NODISCARD
CXFile tidy_getCursorLocation_File( CXCursor cursor );

/**
 * Calls `clang_getCursorUSR()` on the canonical cursor of \a cursor.
 *
 * @param cursor The cursor to use.
 * @return Returns the result of `clang_getCursorUSR()` on the canonical cursor
 * of \a cursor.
 *
 * @note The caller is responsible for freeing the returned string.
 */
NODISCARD
char* tidy_getCursorUSR( CXCursor cursor );

/**
 * Calls `clang_getFileLocation()` and returns the `CXFile`.
 *
 * @param sloc The `CXSourceLocation` to use.
 * @return Returns its `CXFile`.
 *
 * @sa tidy_getSpellingLocation_File()
 */
NODISCARD
inline CXFile tidy_getFileLocation_File( CXSourceLocation sloc ) {
  CXFile file;
  clang_getFileLocation(
    sloc, &file, /*line=*/NULL, /*column=*/NULL, /*offset=*/NULL
  );
  return file;
}

/**
 * Gets a unique ID for \a file.
 *
 * @note Unlike `clang_getFileUniqueID()`, this function never fails.
 *
 * @param file The file to get the unique ID for.
 * @return Returns said unique ID.
 */
NODISCARD
CXFileUniqueID tidy_getFileUniqueID( CXFile file );

/**
 * Calls tidy_getSpellingLocation_File() on \a sloc and returns only the file.
 *
 * @param sloc The source location to get the file from.
 * @return Returns the file of \a sloc.
 *
 * @sa tidy_getCursorLocation_File()
 */
CXFile tidy_getLocation_File( CXSourceLocation sloc );

/**
 * Calls `clang_getSpellingLocation()` and returns only the file.
 *
 * @param sloc The location to use.
 * @return Returns the file of \a sloc.
 *
 * @sa tidy_getFileLocation_File()
 * @sa tidy_getSpellingLocation_Line()
 * @sa tidy_getSpellingLocation_offset()
 */
NODISCARD
inline CXFile tidy_getSpellingLocation_File( CXSourceLocation sloc ) {
  CXFile file;
  clang_getSpellingLocation(
    sloc, &file, /*line=*/NULL, /*column=*/NULL, /*offset=*/NULL
  );
  return file;
}

/**
 * Calls `clang_getSpellingLocation()` and returns only the line.
 *
 * @param sloc The location to use.
 * @return Returns the line of \a sloc.
 *
 * @sa tidy_getSpellingLocation_File()
 * @sa tidy_getSpellingLocation_offset()
 */
NODISCARD
inline unsigned tidy_getSpellingLocation_Line( CXSourceLocation sloc ) {
  unsigned line;
  clang_getSpellingLocation(
    sloc, /*file=*/NULL, &line, /*column=*/NULL, /*offset=*/NULL
  );
  return line;
}

/**
 * Calls `clang_getSpellingLocation()` and returns only the offset.
 *
 * @sa tidy_getSpellingLocation_File()
 * @sa tidy_getSpellingLocation_Line()
 */
NODISCARD
inline unsigned tidy_getSpellingLocation_offset( CXSourceLocation sloc ) {
  unsigned offset;
  clang_getSpellingLocation(
    sloc, /*file=*/NULL, /*line=*/NULL, /*column=*/NULL, &offset
  );
  return offset;
}

/**
 * Calls `clang_getTokenLocation()` and returns only the line.
 *
 * @param tu The `CXTranslationUnit` to use.
 * @param token The `CXToken` to use.
 * @return Returns the line of \a token.
 */
NODISCARD
inline unsigned tidy_getTokenLocation_Line( CXTranslationUnit tu,
                                            CXToken token ) {
  CXSourceLocation const sloc = clang_getTokenLocation( tu, token );
  unsigned line;
  clang_getSpellingLocation(
    sloc, /*file=*/NULL, &line, /*column=*/NULL, /*offset=*/NULL
  );
  return line;
}

/**
 * Similar to `clang_getSpecializedCursorTemplate()` except returns \a cursor
 * if it's not an instantiation of a template instead of returning an invalid
 * cursor.
 *
 * @param cursor The cursor to get the template cursor for.
 * @return Returns the specialized cursor template of \a cursor if it's an
 * instantiation of a template or \a cursor if not.
 */
NODISCARD
CXCursor tidy_getSpecializedCursorTemplate( CXCursor cursor );

/**
 * Calls `clang_isCursorDefinition()` but, in C, also considers tentative
 * definitions as definitions.
 *
 * @remarks
 * @parblock
 * In C, a defintion that does not have an explicit initializer is a "tentative
 * definition":
 *
 *      int a = 0;  // definition
 *      int b;      // tentative definition
 *
 * But we want to consider tentative definitions as real definitions.
 * @endparblock
 *
 * @param cursor The cursor to check.
 * @return Returns `true` if \a cursor is either a definition or, in C, a
 * tentative definition.
 */
NODISCARD
bool tidy_isCursorDefinition( CXCursor cursor );

/**
 * Gets whether the source text has an escaped newline between \a tokens \a
 * token_idx - 1 and \a token_idx.
 *
 * @param tu The translation unit to use.
 * @param tokens The tokens for \a source.
 * @param token_idx The current index into \a tokens.
 * @return Returns `true` only if there's an escaped newline.
 */
NODISCARD
bool tidy_isEscapedNewline( CXTranslationUnit tu, CXToken const *tokens,
                            unsigned token_idx );

/**
 * Gets whether \a sloc is in \a file.
 *
 * @remarks
 * @parblock
 * This is a generalization of `clang_Location_isFromMainFile()` to any file,
 * but it differs in how it treats macros: it uses the _file location_ of \a
 * sloc (via `clang_getFileLocation()`), not the _spelling location_.
 *
 * For a location inside a macro expansion, the file location is where the
 * macro was _expanded_, whereas the spelling location is where the token was
 * _written_ (e.g., in the header that defines the macro).  Consider:
 *
 *      // foo.h
 *      #define DEFINE_FN(N)      int N( void ) { return 0; }
 *
 *      // foo.c
 *      #include "foo.h"
 *      DEFINE_FN( f )
 *
 * The location of `f`'s definition is in `foo.c` even if a spelling-based
 * check were to place the macro's body in `foo.h`.
 * @endparblock
 *
 * @param sloc The location to check.
 * @param file The file to check against.  May be NULL.
 * @return Returns `true` only if \a file is not NULL, \a sloc has a file
 * location, and that file is the same as \a file.
 *
 * @sa tidy_getFileLocation_File()
 */
NODISCARD
bool tidy_Location_isFromFile( CXSourceLocation sloc, CXFile file );

/**
 * Gets whether the two source locations' spelling locations are equal, i.e.,
 * refer to the same file, line, and column.
 *
 * @remarks
 * @parblock
 * Comparing two `CXSourceLocation`s via `clang_equalLocations()` won't work
 * because a raw `CXSourceLocation` is relative to the translation unit, not an
 * included file.
 *
 * For example, if the same header is included more than once (e.g., because it
 * has no include guard), the same text at the same line and column has a
 * different `CXSourceLocation` for each inclusion even though they are the
 * same place in the file being included.  Hence, resolve each location to its
 * spelling location before comparison.
 * @endparblock
 *
 * @param i_loc The first location.
 * @param j_loc The second location.
 * @return Returns `true` only if \a i_loc and \a j_loc spelling locations are
 * equal.
 */
NODISCARD
bool tidy_spellingLocation_isEqual( CXSourceLocation i_loc,
                                    CXSourceLocation j_loc );

/**
 * Gets whether a token continues a logical line.
 *
 * @param tu The translation unit of \a tokens.
 * @param tokens The array of tokens.
 * @param token_idx The index of the token to check.
 * @param plast_line A pointer to the line on which the logical line currently
 * ends.  If `true` is returned, it's updated to the line on which the token
 * ends.
 * @return Returns `true` only if `tokens[token_idx]` isn't separated from what
 * came before by a newline that is neither escaped nor inside a comment.
 */
NODISCARD
bool tidy_Token_continuesLine( CXTranslationUnit tu, CXToken const tokens[],
                               unsigned token_idx, unsigned *pend_line );

/**
 * Gets a pointer to the next non-comment token in \a tokens, if any.
 *
 * @param tokens The array of tokens.
 * @param token_count The length of \a tokens.
 * @param ptoken_idx A pointer to the current token index.  It is updated to be
 * either the index of the next non-comment token or \a token_count if none.
 * @return Returns a pointer to the next non-comment token or NULL for none.
 *
 * @sa tidy_Token_getPrev()
 */
NODISCARD
CXToken const* tidy_Token_getNext( CXToken const tokens[], unsigned token_count,
                                   unsigned *ptoken_idx );

/**
 * Gets the next non-null preprocessor directive, if any.
 *
 * @param tu The translation unit of \a tokens.
 * @param tokens The array of tokens.
 * @param token_count The length of \a tokens.
 * @param ptoken_idx A pointer to the index to start at.  If `true` is
 * returned, it's updated to the index of the directive name.
 * @param pend_line If `true` is returned, set to the line on which the
 * directive name ends.
 * @return Returns `true` only if a directive name was found.
 */
NODISCARD
bool tidy_Token_getNextCPPDirective( CXTranslationUnit tu,
                                     CXToken const tokens[],
                                     unsigned token_count,
                                     unsigned *ptoken_idx,
                                     unsigned *pend_line );

/**
 * Gets a pointer to the previous non-comment token in \a tokens, if any.
 *
 * @param tokens The array of tokens.
 * @param ptoken_idx A pointer to the current token index.  It is updated to be
 * either the index of the previous non-comment token or -1 if none.
 * @return Returns a pointer to the next non-comment token or NULL for none.
 *
 * @sa tidy_Token_getNext()
 */
NODISCARD
CXToken const* tidy_Token_getPrev( CXToken const tokens[], int *ptoken_idx );

/**
 * Gets the cursor for the scoped symbol from \a tokens.
 *
 * @param tu The translation unit to use.
 * @param tokens The array of macro tokens.
 * @param token_count The length of \a tokens.
 * @param ptoken_idx A pointer to the current index within \a tokens.
 * @param scope_csr The scope to look in.
 * @param lang The language of the source file being tidied.
 * @return Returns said cursor or the null cursor for none.
 */
NODISCARD
CXCursor tidy_Token_getScopedNameCursor( CXTranslationUnit tu,
                                         CXToken const tokens[],
                                         unsigned token_count,
                                         unsigned *ptoken_idx,
                                         CXCursor scope_csr,
                                         enum CXLanguageKind lang );

/**
 * Gets whether the spelling of \a token is the scope qualifier `"::"`.
 *
 * @param tu The translation unit to use.
 * @param token The token to check.
 * @return Returns `true` only if the spelling of \a token equals `"::"`.
 *
 * @sa tidy_Token_isSpellingEqualTo()
 */
NODISCARD
bool tidy_Token_isScopeQualifier( CXTranslationUnit tu, CXToken token );

/**
 * Gets whether the spelling of \a token equals \a value.
 *
 * @param tu The translation unit to use.
 * @param token The token to compare.
 * @param value The value to compare against.
 * @return Returns `true` only if the spelling of \a token equals \a value.
 *
 * @sa tidy_Cursor_isSpellingEqualTo()
 * @sa #tidy_Token_isSpellingEqualToAny()
 * @sa tidy_Token_isScopeQualifier()
 */
NODISCARD
bool tidy_Token_isSpellingEqualTo( CXTranslationUnit tu, CXToken token,
                                   char const *value );

/**
 * Gets whether the spelling of \a token equals any one of a set of values.
 *
 * @param TU The translation unit to use.
 * @param TOKEN The token to compare.
 * @param ... A comma separated list of values to compare against.  It is
 * implicitly NULL terminated.
 * @return Returns the index of the matched value or -1 for none.
 *
 * @sa tidy_Token_isSpellingEqualTo()
 */
#define tidy_Token_isSpellingEqualToAny(TU,TOKEN,...)   \
  tidy_Token_isSpellingEqualToAny_impl( (TU), (TOKEN),  \
                                        (char const*[]){ __VA_ARGS__, NULL } )

/**
 * Gets whether the spelling of \a token equals any one of \a values.
 *
 * @note This function isn't normally called directly; use the
 * #tidy_Token_isSpellingEqualToAny() macro instead.
 *
 * @param tu The translation unit to use.
 * @param token The token to compare.
 * @param values The NULL terminated array of values to compare against.
 * @return Returns the index of the matched value or -1 for none.
 *
 * @sa tidy_Token_isSpellingEqualTo()
 */
NODISCARD
int tidy_Token_isSpellingEqualToAny_impl( CXTranslationUnit tu, CXToken token,
                                          char const *values[static 1] );

/**
 * Gets the canonical, underlying type of \a type.
 *
 * @param type The type to get the underlying type for.
 * @return Returns the underlying type.  If \a type is an array, returns the
 * underlying type of the array element.
 */
NODISCARD
CXType tidy_Type_getUnderlyingType( CXType type );

/**
 * Gets whether \a type is either an lvalur or rvalue reference.
 *
 * @param type The type to check.
 * @return Returns `true` only if \a type is a reference.
 */
NODISCARD
inline bool tidy_Type_isReference( CXType type ) {
  return  type.kind == CXType_LValueReference ||
          type.kind == CXType_RValueReference;
}

/**
 * Gets whether the spelling of \a type equals \a value.
 *
 * @param type The type to compare.
 * @param value The value to compare against.
 * @return Returns `true` only if the spelling of \a type equals \a value.
 */
NODISCARD
bool tidy_Type_isSpellingEqualTo( CXType type, char const *value );

/**
 * Similar to `clang_visitChildren()`, but visits the children of the class
 * definition cursor of \a cursor.
 *
 * @param cls_csr The class cursor whose definition children to visit.
 * @param visitor The visitor function to use.
 * @param data Additional data passed to \a visitor.
 * @return Returns a non-zero value if the traversal was terminated prematurely
 * by the visitor returning `CXChildVisit_Break`.
 */
PJL_DISCARD
unsigned tidy_visitClassChildren( CXCursor cls_csr, CXCursorVisitor visitor,
                                  CXClientData data );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_clang_util_h */
/* vim:set et sw=2 ts=2: */
