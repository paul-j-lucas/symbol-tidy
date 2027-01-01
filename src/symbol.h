/*
**      symbol-tidy -- Symbol tidier
**      src/symbol.h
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

#ifndef tidy_symbol_h
#define tidy_symbol_h

/**
 * @file
 * Declares structures and functions for keeping track of symbols declared and
 * referenced.
 */

// local
#include "pjl_config.h"
#include "hash_table.h"
#include "source.h"

// libclang
#include <clang-c/Index.h>

// standard
#include <stdbool.h>

/**
 * @defgroup tidy-symbols-group Symbols
 * Structures and functions for keeping track of symbols declared and
 * referenced.
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct cxx_dtor_frame     cxx_dtor_frame;
typedef struct svd_cxx_ctor       svd_cxx_ctor;
typedef struct svd_cxx_for_range  svd_cxx_for_range;
typedef struct svd_cxx_mbr        svd_cxx_mbr;
typedef struct svd_cxx_oper       svd_cxx_oper;
typedef struct symbols_vtor_data  symbols_vtor_data;
typedef struct tidy_loc           tidy_loc;
typedef struct tidy_source        tidy_source;
typedef struct tidy_symbol        tidy_symbol;

////////// structs ////////////////////////////////////////////////////////////

/**
 * A source file location.
 */
struct tidy_loc {
  char const   *path;                   ///< File defined in.
  unsigned      line;                   ///< Line defined on.
  unsigned      col;                    ///< Column defined at.
};

/**
 * A symbol referenced in a translation unit.
 */
struct tidy_symbol {
  /**
   * The symbol's unique key.
   *
   * @note
   * @parblock
   * This member _must_ be declared first since both comparison and hash
   * functions rely on C11 §6.7.2.1¶15:
   *
   * > Within a structure object, the ... members ... have addresses that
   * > increase in the order in which they are declared. A pointer to a
   * > structure object ... points to its initial member ... and vice versa.
   * > There may be unnamed padding within a structure object, but not at its
   * > beginning.
   *
   * @endparblock
   */
  char const   *key;

  char const   *name;                   ///< Symbol's name.
  char const   *cxx_prototype;          ///< C++ prototype.
  tidy_symbol  *parent_sym;             ///< Parent symbol, if any.

  /**
   * Symbols referenced from this symbol.
   *
   * @note Entries are pointers to `tidy_symbol`.
   */
  hash_table_t  ref_sym_set;

  /**
   * Location of the symbol's first (canonical) declaration.
   *
   * @remarks
   * @parblock
   * This is set only while the symbol isn't \ref is_defined "defined" and only
   * by a source for which checking for undefined symbols is enabled.  The
   * first location recorded is kept.  Hence, a symbol that's defined when
   * first seen never has one.
   *
   * Its purpose is to give symbols_print_undefined() a location to report, so
   * it's distinct from:
   *
   *  + #def_tloc, the location of the definition (or, for a declaration-only
   *    configured root, a fallback location to report).
   *
   *  + \ref ts_ext_link::header_dec_tloc "header_dec_tloc", which is set only
   *    for a defined symbol that's a candidate for internal linkage whose
   *    first declaration is in a header.
   *
   * @endparblock
   *
   * @note If no declaration is visited, its \ref tidy_loc::path "path" will be
   * NULL.
   *
   * @sa is_defined
   * @sa symbols_print_undefined()
   */
  tidy_loc      dec_tloc;

  /**
   * Location where the symbol is defined; if via a macro, where expanded.
   *
   * @remarks
   * @parblock
   * If the symbol was defined by a macro, this location is where the macro was
   * invoked, not where the symbol's name was written (see \ref macro).
   *
   * The \ref tidy_loc::path "path" is the file containing the definition, so
   * it's not necessarily the same as the path of the source file being tidied.
   * Symbols defined in headers have the header's path: \ref
   * ts_ext_link::is_def_in_main_file "is_def_in_main_file" says whether the
   * definition is in the source's main file.
   *
   * If no definition was ever visited, or it's in a file that isn't a source
   * file (e.g., a standard header), its \ref tidy_loc::path "path" is NULL and
   * its \ref tidy_loc::line "line" is 0 that make the symbol \ref is_dead
   * "dead".
   * @endparblock
   *
   * @sa symbol_add_def()
   * @sa ts_ext_link::header_dec_tloc
   * @sa ts_macro::spelling_tloc
   */
  tidy_loc      def_tloc;

  /**
   * Fields only for detecting unneeded external linkage.
   */
  struct ts_ext_link {
    /**
     * Location where first declared, but only if in a header and only if \ref
     * is_maybe_int_link is `true`.
     *
     * @note Only the location of the _first_ declaration is stored.  Any
     * others, in headers or elsewhere, aren't.
     *
     * @note For a declaration generated by a macro, it's where the name was
     * written, not where the macro was invoked.
     *
     * @par Example
     * @parblock
     * To see the difference between \ref header_dec_tloc and \ref def_tloc,
     * consider:
     *
     *      // foo.h
     *      int f( void );              // line 2
     *
     *      // foo.c
     *      #include "foo.h"
     *
     *      int f( void ) {             // line 4
     *        return 42;
     *      }
     *
     * Then:
     *
     *  + header_dec_tloc = `"foo.h":2,5`
     *  + def_tloc = `"foo.c":4,5`
     *
     * @endparblock
     *
     * @sa def_tloc
     */
    tidy_loc    header_dec_tloc;

    unsigned    def_tsid;               ///< Source of most recent definition.
    unsigned    ref_tsid;               ///< The one source that referenced it.
    bool        is_def_in_main_file;    ///< Defined in source's main file?
    bool        is_maybe_int_link;      ///< Could maybe be `static`?
    bool        is_ref_from_other_file; ///< Referenced from other file?
  } ext_link;

  /**
   * Fields only for when a symbol was defined via a macro expansion.
   *
   * @par Example
   * @parblock
   * To see the difference between \ref spelling_tloc and \ref def_tloc,
   * consider:
   *
   *      // foo.h
   *      #define DEF_FN(FN)      int FN( void ) { return 42; }
   *
   *      // foo.c
   *      #include "foo.h"
   *
   *      DEF_FN( bar )                 // line 4
   *
   * Then for the symbol `bar`:
   *
   *  + \ref def_tloc = `"foo.c":4,1` (`DEF_FN` is invoked here)
   *  + \ref spelling_tloc = `4,9` (`bar` is written here)
   *  + \ref name = `"DEF_FN"`
   *  + \ref name_tloc = `"foo.h":2,9` (`DEF_FN` is defined here)
   * @endparblock
   *
   * @par Example
   * @parblock
   * If the symbol's name is part of the macro's definition:
   *
   *      // foo.h
   *      #define DEF_FN(RV)      int bar( void ) { return (RV); }
   *
   *      // foo.c
   *      #include "foo.h"
   *
   *      DEF_FN( 42 )                  // line 4
   *
   * Then for the symbol `bar`:
   *
   *  + \ref def_tloc = `"foo.c":4,1` (`DEF_FN` is invoked here)
   *  + \ref spelling_tloc = `"foo.h":2,29` (`bar` is here)
   *  + \ref name = `"DEF_FN"`
   *  + \ref name_tloc = `"foo.h":2,9` (`DEF_FN` is defined here)
   * @endparblock
   */
  struct ts_macro {
    /**
     * The name of the macro that defined the symbol.
     */
    char const *name;

    /**
     * Where \a name was `#define`d.
     *
     * @note If its \ref tidy_loc::path "path" is NULL, it means the location
     * is in the same file as \ref def_tloc.
     */
    tidy_loc    name_tloc;

    /**
     * Where the symbol's name was written in the source.
     *
     * @note If its \ref tidy_loc::path "path" is NULL, it means the location
     * is in the same file as \ref def_tloc.
     */
    tidy_loc    spelling_tloc;
  } macro;

  /**
   * For C++ functions only, USRs (Unified Symbol Resolutions) of user-defined
   * classes and enumerations that appear in the parameter types of this
   * function.
   *
   * @remarks
   * @parblock
   * Templates in standard headers can call a user's functions that are found
   * only by argument-dependent lookup (ADL) at the point of instantiation,
   * e.g., a user-defined `operator<<` called from within
   * `std::ostream_iterator<T>::operator=()`.
   *
   * Libclang's C API neither visits template instantiations nor records ADL
   * candidates for dependent calls, so no reference to such a function is ever
   * seen.
   *
   * This set and the global sets in `symbol.c` are used to decide whether such
   * a function can be found by ADL from standard template code, and, if so, to
   * mark it as a \ref is_root "root".
   *
   * Unlike other hash tables used in **symbol-tidy**, this one is lazily
   * initialized: it's empty (and allocates nothing) for every symbol that
   * isn't a C++ template function with at least one user-defined class among
   * its parameter types.
   * @endparblock
   *
   * @note Entries are strings stored internally.
   *
   * @sa https://en.cppreference.com/cpp/language/adl
   * @sa https://en.wikipedia.org/wiki/Argument-dependent_name_lookup
   */
  hash_table_t  cxx_adl_usr_set;

  /**
   * Is this symbol's name exempt from unneeded forward declarations?
   *
   * @note Ignoring symbols for the source being visited is handled separately
   * via symbols_vtor_data::ignore_forward.
   */
  bool          ignore_forward;

  /**
   * Is this symbol's name exempt from redundant declarations?
   */
  bool          ignore_redundant;

  /**
   * Is this symbol exempt from being reported as unused?
   *
   * @remarks
   * @parblock
   * This is determined by \ref TIDY_IGNORE_UNUSED bit of \ref opt_ignore for
   * the file in which the symbol is declared --- _not_ by the source file that
   * happens to include that file.  For example, if \ref TIDY_IGNORE_UNUSED is
   * set for `foo.h`, then only the symbols declared in `foo.h` are exempt no
   * matter which source includes it.
   *
   * Unlike \ref is_dead "is_dead", it affects _only_ whether the symbol is
   * reported as unused: the symbol is still \ref is_defined "defined" (so it
   * is never reported as undefined), still marks everything it references as
   * used (if it's itself used), and is still considered for unneeded external
   * linkage and unneeded forward declarations.
   * @endparblock
   *
   * @sa symbol_is_unused()
   */
  bool          ignore_unused;

  /**
   * Is this symbol "dead"?
   *
   * @remarks
   * @parblock
   * A "dead" symbol is one that is excluded from being considered unused (even
   * if it is unused).  A symbol becomes dead if any of the following are true:
   *
   *  + Its \ref tidy_symbol::def_tloc "def_tloc"<tt>.</tt>\ref tidy_loc::path
   *    "path" is NULL (as it is if no definition was visited or it's in a file
   *    that isn't a source file, e.g., a standard header).
   *
   *  + It has a `maybe_unused` attribute.
   *
   *  + It's a parameter of a function-like macro (\ref is_macro_param) that is
   *    itself unused.  (The macro is reported instead.)
   *
   *  + It's within an unused scope (\ref is_scope).
   *
   * @endparblock
   */
  bool          is_dead;

  /**
   * Is this symbol defined somewhere (or doesn't need to be)?
   *
   * @remarks
   * @parblock
   * This is set to `true` when:
   *
   *  + A definition of the symbol is visited (not merely its declaration).
   *
   *  + The symbol is never explicitly defined by design (e.g., a pure virtual
   *    member function) or an implicitly declared member (e.g., a default
   *    constructor) that the compiler defines.
   *
   *  + The symbol is of a kind that can't be forward declared (e.g., an
   *    enumeration).
   *
   * This is used to decide whether:
   *
   *  + A configured root stays a root: it must be defined or referenced.
   *  + The symbol is reported by symbols_print_undefined().
   *
   * @endparblock
   */
  bool          is_defined;

  /**
   * Is this symbol a parameter of a function-like macro?
   *
   * @remarks Such a symbol is added only if the parameter is unused and its
   * \ref parent_sym is the macro's symbol.  It's reported only if the macro
   * itself isn't reported as unused.
   */
  bool          is_macro_param;

  /**
   * Is this a "root" symbol?
   *
   * @remarks
   * @parblock
   * To mark symbols as \ref is_used "used", we have to iterate over
   * all symbols collected from a program looking for "root" symbols.  For each
   * root symbol, mark it as used and also mark every symbol on its \ref
   * ref_sym_set as used.  All symbols not reachable from a root symbol are
   * unused.
   *
   * In C, the only root symbols are `main()` and preprocessor macros used in
   * conditional compilation directives (`#if`, `#ifdef`, etc.). In C++, the
   * following are also roots:
   *
   *  + All symbols in system headers since template code calls back into user
   *    code, so they should be marked as roots.
   *
   *  + All variables of types that have constructors.  Even if such variables
   *    are apparently unused, their constructors might have side effects
   *    (e.g., locking a mutex), so they have to be marked as a root.
   *
   *  + All user-defined `operator()` functions due to limitations of
   *    libclang's C API.
   * @endparblock
   */
  bool          is_root;

  /**
   * Is this symbol a scope?
   *
   * @remarks
   * @parblock
   * Consider a class:
   *
   *      struct point {
   *        point() : x{ 0 }, y{ 0 } { }
   *        int x, y;
   *      };
   *
   * It has the symbols `point`, `point::point()`, `point::x`, and `point::y`.
   * If all are unused (meaning the entire `struct` is unused), it's much less
   * verbose and necessary to report only that `point` (the `struct`) is unused
   * rather than reporting that every symbol "in" `point` is unused also.
   * @endparblock
   *
   * @sa symbol_in_unused_scope()
   * @sa tidy_Cursor_isEnclosingScope()
   */
  bool          is_scope;

  bool          is_used;                ///< Is this symbol used?
};

/**
 * Additional data passed to symbols_vtor().
 */
struct symbols_vtor_data {
  tidy_source  *source;           ///< Source file being tidied.
  tidy_symbol  *curr_sym;         ///< Current symbol, if any.
  bool          ignore_extern;    ///< Ignore unneeded external linkage?
  bool          ignore_forward;   ///< Ignore unneeded forward declarations?
  bool          ignore_redundant; ///< Ignore redundant declarations?
  bool          ignore_undefined; ///< Ignore undefined symbols?

  /**
   * Printed "symbols:" header?
   */
  bool          printed_symbols_header;

  /**
   * A unique ID for every non-standard-header cursor visited by symbols_vtor()
   * restarting at 1 for every translation unit.
   *
   * @remarks Unlike cursors' offsets that are comparable only within a single
   * file, this visit ID gives a total ordering that is comparable across an
   * entire translation unit.
   *
   * @note This relies on clang_visitChildren() visiting cursors in source code
   * order (including `#include`d files).
   */
  unsigned      visit_id;

  /**
   * Mini file_previously_seen() result cache that allows cursors from header
   * files we've already visited to be skipped.
   */
  struct svd_fps_cache {
    CXFile      last_file;        ///< The file for the last cursor.
    bool        last_seen;        ///< Saw \ref last_file?
  } fps_cache;

  /**
   * Additional data for visit_Constructor().
   */
  struct svd_cxx_ctor {
    CXCursor    ctor_csr;         ///< Constructor's cursor.
  } cxx_ctor;

  /**
   * Additional data for cxx_dtor_add_ref().
   */
  struct svd_cxx_dtor {
    cxx_dtor_frame const *top;    ///< The top destructor frame.
  } cxx_dtor;

  /**
   * Additional data for visit_CXXForRangeStmt().
   */
  struct svd_cxx_for_range {
    CXCursor    cls_csr;          ///< Class being iterated over.
    CXCursor    begin_csr;        ///< Found `begin()` cursor, if any.
    CXCursor    end_csr;          ///< Found `end()` cursor, if any.
    bool        is_const;         ///< Is the range-for `const`?
  } cxx_for_range;

  /**
   * Additional data for cxx_mbr_add_refs_by_name().
   */
  struct svd_cxx_mbr {
    char const *name;             ///< Member name to match.
    bool        found;            ///< Found at least one member?
  } cxx_mbr;

  /**
   * The cursor of the out-of-line class template member being visited, if any.
   *
   * @remarks
   * @parblock
   * An out-of-line member has its own template parameters that are distinct
   * from those of its class template, e.g.:
   *
   *      template<typename T>
   *      struct S {
   *        void f();
   *      };
   *
   *      template<typename X>
   *      void S<X>::f() {
   *        T t;
   *      }
   *
   * Here, the use of `X` has to count as a use of `T`, so this is used to map
   * the former to the latter.
   * @endparblock
   */
  CXCursor cxx_ool_tmpl_mbr_csr;

  /**
   * Additional data for cxx_oper_add_refs().
   */
  struct svd_cxx_oper {
    char const *name;             ///< Operator name, e.g., `operator new`.
    char const *array_name;       ///< Operator name, e.g., `operator new[]`.
    bool        found;            ///< Found at least one operator?
  } cxx_oper;
};

////////// extern functions ///////////////////////////////////////////////////

/**
 * Adds a reference from \ref symbols_vtor_data::curr_sym "curr_sym" to the
 * symbol for \a to_csr, or mark the latter as a \ref tidy_symbol::is_root
 * "root".
 *
 * @param to_csr The cursor whose symbol to add a reference to or be marked as
 * a \ref tidy_symbol::is_root "root".
 * @param svd The symbols_vtor_data to use.
 *
 * @sa symbol_add_ref()
 */
void cursor_add_ref( CXCursor to_csr, symbols_vtor_data *svd );

/**
 * Initializes \a svd.
 *
 * @param svd The symbols_vtor_data to initialize.
 * @param source The tidy_source being visited.
 */
void svd_init( symbols_vtor_data *svd, tidy_source *source );

/**
 * Adds a symbol to tidy_symbol_set unless it already exists.
 *
 * @param sym_csr The cursor for the symbol to add.
 * @param svd The symbols_vtor_data to use.
 * @return Returns a new or existing tidy_symbol, or NULL if it is excluded or
 * could could not be added.
 */
NODISCARD
tidy_symbol* symbol_add( CXCursor sym_csr, symbols_vtor_data *svd );

/**
 * Adds a symbol for an unused parameter of a function-like macro.
 *
 * @remarks Libclang has no cursor for a macro parameter, so symbol_add() can't
 * be used.
 *
 * @param token The token of the parameter's name in the macro's definition.
 * @param svd The symbols_vtor_data to use.  Its `curr_sym` must be the
 * macro's symbol.
 */
void symbol_add_macro_param( CXToken token, symbols_vtor_data *svd );

/**
 * Adds a reference from \a from_sym to \a to_sym, or mark \a to_sym as a \ref
 * tidy_symbol::is_root "root".
 *
 * @param from_sym The symbol to add a reference from. If NULL, \a to_sym is
 * marked as a \ref tidy_symbol::is_root "root".
 * @param to_sym The symbol to add a reference to or be marked as a \ref
 * tidy_symbol::is_root "root".
 * @param svd The symbols_vtor_data to use.
 *
 * @sa cursor_add_ref()
 */
void symbol_add_ref( tidy_symbol *from_sym, tidy_symbol *to_sym,
                     symbols_vtor_data const *svd );

/**
 * Initializes the internal set of all symbols in the translation unit.
 *
 * @note This function must be called exactly once.
 */
void symbols_init( void );

/**
 * Marks all \ref tidy_symbol::is_used "used" symbols as used and \ref
 * tidy_symbol::is_dead "dead" symbols as dead.
 *
 * @return Returns the number of unused, alive symbols.
 */
NODISCARD
unsigned symbols_mark_used( void );

/**
 * Determines the number of undefined symbols and prints them.
 *
 * @return Returns the number of undefined symbols.
 */
unsigned symbols_print_undefined( void );

/**
 * Determines the number of symbols that have external linkage unnecessarily
 * and prints them.
 *
 * @return Returns the number of symbols that have external linkage
 * unnecessarily.
 */
unsigned symbols_print_unneeded_external( void );

/**
 * Prints the unused symbols.
 *
 * @param unused_count The number of unused symbols.
 */
void symbols_print_unused( unsigned unused_count );

/**
 * Visits all symbols in \a source.
 *
 * @param svd The symbols_vtor_data to use.
 */
void symbols_visit( symbols_vtor_data *svd );

////////// extern variables ///////////////////////////////////////////////////

/**
 * Set of all symbols across all source files.
 *
 * @note Entries are \ref tidy_symbol objects stored internally.
 */
extern hash_table_t tidy_symbol_set;

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_symbol_h */
/* vim:set et sw=2 ts=2: */
