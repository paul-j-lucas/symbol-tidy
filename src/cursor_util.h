/*
**      symbol-tidy -- Symbol tidier
**      src/cursor_util.h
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

#ifndef tidy_cursor_util_h
#define tidy_cursor_util_h

/**
 * @file
 * Declares utility functions for libclang cursors.
 */

// local
#include "pjl_config.h"
#include "options.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <stdbool.h>

/// @endcond

/**
 * @defgroup tidy-cursor-util-group Cursor Utilities
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

/**
 * Gets whether \a cursor is nested, at any depth, within a class (or
 * enumeration) that is ignored via the `ignore-symbols` key.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is within an ignored class (or
 * enumeration).
 */
NODISCARD
bool cursor_in_ignored_class( CXCursor cursor );

/**
 * Gets whether \a sym_csr is configured to be a root symbol, either:
 *
 *  + Directly, via cursor_is_explicit_config_root(); or:
 *
 *  + Being a C++ member function of a class that's a root so the member
 *    functions of a root class needn't be listed individually.
 *
 * @remarks Being configured as a root isn't sufficient to be treated as one.
 *
 * @param sym_csr The symbol's (canonical) cursor to check.
 * @param sym_name The scoped name of the symbol.
 * @return Returns `true` only if \a sym_csr is configured to be a root.
 *
 * @sa cursor_is_explicit_config_root()
 */
NODISCARD
bool cursor_is_config_root( CXCursor sym_csr, char const *sym_name );

/**
 * Gets whether \a cursor is for a symbol definition.
 *
 * @param cursor The cursor to check.
 * @return Returns `true` only if \a cursor is for a symbol definition.
 *
 * @sa cursor_visit_def()
 */
NODISCARD
bool cursor_is_definition( CXCursor cursor );

/**
 * Gets whether \a sym_csr should be excluded from the global set.
 *
 * @param sym_csr The symbol's cursor to check.
 * @param sym_name The scoped name of \a sym_csr.
 * @param sym_path The cursor's file.
 * @return Returns `true` only if \a sym_csr is excluded.
 */
NODISCARD
bool cursor_is_excluded( CXCursor sym_csr, char const *sym_name,
                         char const *sym_path );

/**
 * Gets whether \a cursor should be ignored.
 *
 * @param cursor The cursor to check.
 * @param ignore That \a cursor should be ignored with respect to.
 * @return Returns `true` only if \a cursor should be ignored with respect to
 * \a ignore.
 */
NODISCARD
bool cursor_is_ignored( CXCursor cursor, tidy_ignore ignore );

/**
 * Gets whether \a sym_csr is a definition of the kind of symbol that could be
 * given internal linkage: a non-member, non-template function or variable that
 * currently has external linkage.
 *
 * @param sym_csr The definition's cursor to check.
 * @return Returns `true` only if \a sym_csr could be `static`.
 */
NODISCARD
bool cursor_is_maybe_int_link( CXCursor sym_csr );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_cursor_util_h */
/* vim:set et sw=2 ts=2: */
