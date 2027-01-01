/*
**      symbol-tidy -- Symbol tidier
**      src/cxx_adl.h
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

#ifndef tidy_cxx_adl_h
#define tidy_cxx_adl_h

/**
 * @file
 * Defines functions for dealing with C++ argument-dependent lookup (ADL).
 */

// local
#include "pjl_config.h"
#include "hash_table.h"

// libclang
#include <clang-c/Index.h>

// standard
#include <stdbool.h>

/**
 * @defgroup tidy-cxx-adl-group C++ ADL
 * Functions for dealing with C++ argument-dependent lookup (ADL).
 *
 * @sa https://en.wikipedia.org/wiki/Argument-dependent_name_lookup
 * @{
 */

////////// extern variables ///////////////////////////////////////////////////

/**
 * Set of names referenced via an `OverloadedDeclRef` from within standard
 * headers, e.g., `operator<<`: such a reference is a dependent call that may
 * find user-defined functions by argument-dependent lookup (ADL) when
 * instantiated.
 *
 * @par Example
 * @parblock
 * Given:
 *
 *      struct S { };
 *
 *      std::ostream& operator<<( std::ostream&, S const& );
 *
 *      void f( std::vector<S> const &v ) {
 *        std::copy( v.begin(), v.end(),
 *                   std::ostream_iterator<S>( std::cout ) );
 *      }
 *
 * `operator<<` is never referenced by name in user code: it's called only by
 * `std::ostream_iterator<S>::operator=` in `<iterator>` via an unqualified
 * dependent expression like `*out_stream << value`.  Hence, `operator<<` is
 * added to this set.
 *
 * Since `S`, a parameter type of `operator<<`, is also a template argument of
 * a type used in user code, cxx_adl_mark_roots() marks `operator<<` as a root
 * so it isn't reported as unused.
 * @endparblock
 *
 * @note Entries are strings stored internally.
 */
extern hash_table_t cxx_adl_name_set;

////////// extern functions ///////////////////////////////////////////////////

/**
 * Adds the USRs (Unified Symbol Resolutions) of the user-defined classes (and
 * enumerations) in \a type to \a set, descending through pointers, references,
 * arrays, and, recursively, template arguments.
 *
 * @remarks Classes (and enumerations) declared in standard headers are never
 * added to \a set, though their template arguments are still considered. A
 * user's function can't be found by argument-dependent lookup (ADL) through
 * `std` (or any other standard namespace) alone.
 *
 * @param type The type to collect from.
 * @param skip_top If `true`, the outermost class itself is not added (but its
 * template arguments are considered).
 * @param set The set to add to.
 */
void cxx_adl_collect_classes( CXType type, bool skip_top, hash_table_t *set );

/**
 * Initializes C++ argument-dependent lookup (ADL) data structures.
 *
 * @note This function must be called exactly once.
 */
void cxx_adl_init( void );

/**
 * Marks as roots all user-defined free functions that template code in
 * standard headers can call via argument-dependent lookup (ADL).
 *
 * @remarks
 * @parblock
 * A function is marked only if _both_ are true:
 *
 *  1. Its (unqualified) name was referenced by a dependent call in a standard
 *     header, e.g., `operator<<`.
 *
 *  2. At least one user-defined class in its parameter types is also a
 *     template argument of some type used in user code.
 *
 * Condition 2 is what prevents every user `operator<<` from being marked
 * merely because some standard header shifts a dependent integer.
 * @endparblock
 *
 * @par Example
 * @parblock
 * Given:
 *
 *      struct S { };
 *      struct T { };
 *
 *      void dump( S const& ) { }                                 // fails 1
 *
 *      std::ostream& operator<<( std::ostream &os, S const& ) {  // marked
 *        return os;
 *      }
 *
 *      std::ostream& operator<<( std::ostream &os, T const& ) {  // fails 2
 *        return os;
 *      }
 *
 *      void f( std::vector<S> const &v ) {
 *        std::copy( v.begin(), v.end(),
 *                   std::ostream_iterator<S>( std::cout ) );
 *        T t;
 *      }
 *
 * Only the first `operator<<` is marked.  The second one isn't because `T` is
 * never a template argument, and `dump` isn't because no standard header makes
 * a dependent call by that name.  Both are reported as unused.
 * @endparblock
 */
void cxx_adl_mark_roots( void );

/**
 * Adds \a name to the global argument-dependent lookup (ADL) name set.
 *
 * @param name The name to add.
 */
void cxx_adl_name_set_add( char const *name );

/**
 * Adds the USRs (Unified Symbol Resolutions) of user-defined classes appearing
 * as template arguments of \a type to cxx_adl_type_set; if \a type is a
 * function type, its result and parameter types are considered.
 *
 * @par Example
 * @parblock
 * Given:
 *
 *      struct K { };
 *      struct V { };
 *      struct S { };
 *
 *      std::map<K,V*> m;                 // adds K and V
 *      std::vector<std::vector<S>> vv;   // adds S
 *      S s;                              // adds nothing
 *      std::vector<S> f( K const& );     // adds S, but not K
 *
 * `S s` adds nothing because the outermost class is never added: only classes
 * used as template arguments are.  For the same reason, `f`'s parameter type
 * `K const&` adds nothing.
 * @endparblock
 *
 * @param type The type to collect from.
 */
void cxx_adl_type_set_add( CXType type );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_cxx_adl_h */
/* vim:set et sw=2 ts=2: */
