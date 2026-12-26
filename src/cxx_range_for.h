/*
**      symbol-tidy -- Symbol tidier
**      src/cxx_range_for.h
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

#ifndef cxx_range_for_h
#define cxx_range_for_h

/**
 * @file
 * Declares functions for dealing with C++ range-based `for` statements and the
 * `begin()` and `end()` functions they call.
 */

// local
#include "pjl_config.h"
#include "symbol.h"

// libclang
#include <clang-c/Index.h>

// standard
#include <stdbool.h>

/**
 * @defgroup tidy-cxx-range-for-group C++ Range-For
 * Functions for dealing with C++ range-based `for` statements and the
 * `begin()` and `end()` functions they call.
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

/**
 * Records \a fn_csr if it is a `begin` or `end` function having the signature
 * of one that a range-based `for` statement could call, so that
 * cxx_dependent_begin_end_resolve() can later find it without walking the
 * translation unit again.
 *
 * @remarks
 * @parblock
 * The signature is:
 *
 *  + For a member function, no parameters.
 *
 *  + For a non-member function, one lvalue or rvalue reference parameter whose
 *    type is a class.
 *
 * The constness of the member function or of the parameter is recorded too.
 * @endparblock
 *
 * @param fn_csr The cursor of a function or member function.
 */
void cxx_begin_end_fn_record( CXCursor fn_csr );

/**
 * Adds references from every range-based `for` statement recorded by
 * cxx_dependent_range_for_record() to the `begin()` and `end()` functions that
 * it calls, then forgets everything recorded for the translation unit.
 *
 * @remarks
 * @parblock
 * A range whose type depends on a template parameter can't be resolved when
 * the template is visited: which `begin()` and `end()` get called isn't known
 * until the template is instantiated, and libclang doesn't expose an
 * instantiation's body.
 *
 * However, libclang does expose each instantiation of a function template and
 * its parameters' types after substitution.  So if the range is a parameter of
 * a function template (e.g., `T &t` or `dep<T> &d`), then for every
 * instantiation recorded by cxx_fn_template_record(), the range's actual type
 * is the instantiated parameter's type, and the `begin()` and `end()` it calls
 * are found the same way as for any other range-based `for` statement.
 *
 * This is used only if every instantiation of the template can be seen: the
 * template must not also be named by a dependent call in another template
 * (see cxx_dependent_ref_record()), nor by ADL from a standard header.
 * Otherwise, or if the range isn't a parameter, every `begin()` and `end()`
 * recorded by cxx_begin_end_fn_record() having the same constness is
 * referenced, since the range's type can't be determined.
 *
 * Instantiation-time lookup finds members of the argument's class and non-
 * members by ADL _as of the point of instantiation_, so functions declared
 * _after_ the template (but before its use) count.  Hence, this must be called
 * only after the entire translation unit has been visited.
 * @endparblock
 *
 * @note The fallback intentionally over-approximates: a function that matches
 * the signature is referenced even if no instantiation would call it.  The
 * cost of a false "used" is a missed unused symbol, but the cost of a false
 * "unused" would be advising the removal of a function that is needed.
 *
 * @param svd The symbols_visitor_data of the translation unit just tidied.
 */
void cxx_dependent_begin_end_resolve( symbols_visitor_data *svd );

/**
 * Records the range-based `for` statement currently being visited, whose
 * range's type is dependent, so that cxx_dependent_begin_end_resolve() can
 * later add references from the current symbol.
 *
 * @remarks The references come from \a svd's current symbol.  If there is
 * none, they're file-scope references that make `begin()` and `end()` roots,
 * like any other reference from there.
 *
 * @param range_expr The range expression.
 * @param is_const Whether the range being iterated over is `const`.
 * @param maybe_const If `true`, the range might be `const` once instantiated,
 * e.g., if its type is a bare template parameter.
 * @param svd The symbols_visitor_data to use.
 */
void cxx_dependent_range_for_record( CXCursor range_expr, bool is_const,
                                     bool maybe_const,
                                     symbols_visitor_data *svd );

/**
 * Records that a dependent call to \a overloaded_csr's name was seen, i.e., a
 * call within a template whose callee is chosen only when that template is
 * instantiated.
 *
 * @remarks If the name is that of a function template, not all of its
 * instantiations can then be seen, so cxx_dependent_begin_end_resolve() doesn't
 * rely on the ones that can.
 *
 * @param overloaded_csr The cursor of a `CXCursor_OverloadedDeclRef`.
 */
void cxx_dependent_ref_record( CXCursor overloaded_csr );

/**
 * Attempts to find both the `begin()` and `end()` functions called by a C++
 * range-based `for` statement on an object of the class \a cls_csr.
 *
 * @param cls_csr The class's cursor.
 * @param svd The symbols_visitor_data to use.  If found, \ref
 * symbols_visitor_data::cxx_for_range "cxx_for_range" is updated.
 * @return Returns `true` only if both are found.
 */
NODISCARD
bool cxx_find_begin_end( CXCursor cls_csr, symbols_visitor_data *svd );

/**
 * Records \a ref_csr if it is a specialization of a function template, i.e.,
 * an instantiation, so that cxx_dependent_begin_end_resolve() can later find
 * the actual types of the function's parameters.
 *
 * @param ref_csr The cursor of what was referenced.
 * @param tmpl_sym The symbol for \a ref_csr, which for a specialization is the
 * function template's symbol.
 */
void cxx_fn_template_record( CXCursor ref_csr, tidy_symbol *tmpl_sym );

/**
 * Initializes the data for dealing with range-based `for` statements.
 *
 * @note This function must be called exactly once.
 */
void cxx_range_for_init( void );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* cxx_range_for_h */
/* vim:set et sw=2 ts=2: */
