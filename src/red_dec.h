/*
**      symbol-tidy -- Symbol tidier
**      src/red_dec.h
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

#ifndef tidy_red_dec_h
#define tidy_red_dec_h

/**
 * @file
 * Declares functions for finding and printing redundant declarations within a
 * single translation unit from different headers.
 */

// local
#include "pjl_config.h"
#include "symbol.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

/// @endcond

/**
 * @defgroup tidy-red-dec-group Redundant Declarations
 * Functions for finding redundant declarations.
 *
 * @remarks A declaration of a function is redundant if it's declared in two
 * different headers.
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

/**
 * Records \a fn_csr as a candidate redundant declaration.
 *
 * @param fn_csr The cursor for a `CXCursor_FunctionDecl` that is _not_ a
 * definition.
 * @param svd The symbols_visitor_data to use.
 */
void red_dec_maybe_add( CXCursor fn_csr, symbols_visitor_data const *svd );

/**
 * Initializes redundant declarations.
 *
 * @note This function must be called exactly once.
 */
void red_decs_init( void );

/**
 * Prints all redundant declarations found in \a source.
 *
 * @param source The tidy_source to print the declarations for.
 * @return Returns the number of redundant declarations for \a source.
 */
NODISCARD
unsigned red_decs_print( tidy_source const *source );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_red_dec_h */
/* vim:set et sw=2 ts=2: */
