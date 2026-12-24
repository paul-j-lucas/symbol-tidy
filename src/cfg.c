/*
**      symbol-tidy -- Symbol tidier
**      src/cfg.c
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
 * Defines functions for reading and querying an **symbol-tidy**
 * configuration file.
 */

// local
#include "pjl_config.h"
#include "cfg.h"
#include "array.h"
#include "bit_util.h"
#include "cli_options.h"
#include "cli_util.h"
#include "cxx_util.h"
#include "fnv1a.h"
#include "hash_table.h"
#include "options.h"
#include "path_util.h"
#include "print.h"
#include "str_util.h"
#include "strbuf.h"
#include "symbol-tidy.h"
#include "test_util.h"
#include "toml_lite.h"
#include "util.h"
#include "verbose.h"

/// @cond DOXYGEN_IGNORE

// standard
#include <assert.h>
#include <errno.h>
#if HAVE_PWD_H
# include <pwd.h>                       /* for getpwuid() */
#endif /* HAVE_PWD_H */
#include <stdbool.h>                    /* for uint64_t */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>                     /* for getenv(), ... */
#include <string.h>
#include <sysexits.h>
#include <unistd.h>                     /* for geteuid() */

/// @endcond

/**
 * @addtogroup config-file-group
 * @{
 */

////////// macros /////////////////////////////////////////////////////////////

/**
 * A prefix for a symbol name to mean "in any C++ scope."
 */
#define ANY_CXX_SCOPE_PREFIX      "*::"

/**
 * The maximum number of configuration file layers.
 *
 * @sa cfg_file_find()
 * @sa cfg_read_files()
 */
#define CFG_LAYER_MAX             4

/**
 * Shorthand to mean any table kind.
 *
 * @sa cfg_table_kind
 */
#define TABLE_ANY                 STATIC_CAST( cfg_table_kind, ~0 )

/**
 * The name of the **symbol-tidy** table.
 */
#define TABLE_TIDY_NAME           "symbol-tidy"

////////// enums //////////////////////////////////////////////////////////////

/**
 * Options for the cfg_open() function.
 */
enum cfg_opts {
  CFG_OPT_ERROR_IS_FATAL = 1 << 0,      ///< An error is fatal.
  CFG_OPT_IGNORE_ENOENT  = 1 << 1       ///< Ignore file not found.
};

/**
 * Table kind.
 *
 * @sa #TABLE_ANY
 */
enum cfg_table_kind {
  TABLE_SYMBOL_TIDY = 1 << 0,           ///< The `symbol-tidy` table.
  TABLE_SOURCE      = 1 << 1,           ///< Source table.
  TABLE_SYMBOL      = 1 << 2            ///< Symbol table.
};

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct  cfg_ignore_path   cfg_ignore_path;
typedef struct  cfg_ignore_spec   cfg_ignore_spec;
typedef struct  cfg_key           cfg_key;
typedef enum    cfg_opts          cfg_opts;
typedef struct  cfg_parse_fn_args cfg_parse_fn_args;
typedef struct  cfg_root_symbol   cfg_root_symbol;
typedef enum    cfg_table_kind    cfg_table_kind;

/**
 * Signature for a function that parses the value of a configuration key.
 *
 * @note Functions ending in `_string` are functions that assume the \ref
 * toml_value::type "type" of \a value is #TOML_STRING.
 *
 * @param cfg The configuration arguments to use.
 */
typedef void (*cfg_parse_fn)( cfg_parse_fn_args const *cfg );

////////// structs ////////////////////////////////////////////////////////////

/**
 * An ignore specification, i.e., what to ignore.
 *
 * @remarks
 * @parblock
 * An instance of this is keyed by `(sym_name, path)`:
 *
 *  | sym_name | path | Means ...                      |
 *  |----------|------|--------------------------------|
 *  | NULL     | set  | Every symbol in that path.     |
 *  | set      | NULL | That symbol in any path.       |
 *  | set      | set  | That symbol only in that path. |
 *
 * Entries with the same name but different paths (including `NULL`) are
 * distinct and can coexist.  When looking up a symbol, more specific entries
 * override less specific ones.
 * @endparblock
 *
 * @sa cfg_symbol_is_ignored()
 */
struct cfg_ignore_spec {
  char const   *sym_name;               ///< A symbol name; if NULL, any name.
  char const   *path;                   ///< A path; if NULL, any path.
  unsigned      last_mod_layer_id;      ///< Last modified configuration layer.
  tidy_ignore   ignore;                 ///< What to ignore.
  tidy_ignore   mask;                   ///< Which bits of \ref ignore matter?
  bool          in_any_cxx_scope;       ///< Match \ref sym_name in any scope?
};

/**
 * A path to ignore.
 */
struct cfg_ignore_path {
  /**
   * The path to ignore.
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
  char const *path;

  unsigned    last_mod_layer_id;        ///< Last modified configuration layer.
};

/**
 * Configuration key (in a table).
 */
struct cfg_key {
  char const     *name;                 ///< Key name.
  cfg_table_kind  ok_table_kinds;       ///< Table kind(s) OK in.
  cfg_parse_fn    parse_fn;             ///< Value parsing function.
};

/**
 * Arguments to a cfg_parse_fn.
 */
struct cfg_parse_fn_args {
  char const       *cfg_path;           ///< Configuration file path.
  unsigned          layer_id;           ///< Current configuration file layer.
  toml_table const *table;              ///< Current table.
  cfg_table_kind    table_kind;         ///< Current table kind.
  toml_key const   *key;                ///< Current key.
  toml_value const *value;              ///< Value to parse.
};

/**
 * A root symbol set via the `root-symbols` or `root-symbols-from` keys.
 *
 * @remarks If \ref sym_name is NULL (set via `root-symbols-from`), then \ref
 * path is non-NULL and every symbol declared in that path is a root.
 */
struct cfg_root_symbol {
  char const *sym_name;                 ///< Symbol name; if NULL, any name.
  char const *path;                     ///< Symbol path; if NULL, any path.
  unsigned    last_mod_layer_id;        ///< Last modified configuration layer.
};

////////// local functions ////////////////////////////////////////////////////

static void   color_parse( cfg_parse_fn_args const* );

static void   cfg_ignore_path_cleanup( cfg_ignore_path* );
static void   cfg_ignore_spec_cleanup( cfg_ignore_spec* );

NODISCARD
static FILE*  cfg_open( char const*, cfg_opts );

static void   cfg_root_symbol_cleanup( cfg_root_symbol* );
static void   error_parse( cfg_parse_fn_args const* );

NODISCARD
static char const*  home_dir( void );

static void   ignore_cxx_copy_assigns_parse( cfg_parse_fn_args const* );
static void   ignore_cxx_copy_ctors_parse( cfg_parse_fn_args const* );
static void   ignore_cxx_move_assigns_parse( cfg_parse_fn_args const* );
static void   ignore_cxx_move_ctors_parse( cfg_parse_fn_args const* );
static void   ignore_extern_parse( cfg_parse_fn_args const* );
static void   ignore_extern_symbols_parse( cfg_parse_fn_args const* );
static void   ignore_extern_symbols_parse_string( cfg_parse_fn_args const* );
static void   ignore_forward_parse( cfg_parse_fn_args const* );
static void   ignore_forward_symbols_parse( cfg_parse_fn_args const* );
static void   ignore_forward_symbols_parse_string( cfg_parse_fn_args const* );
static void   ignore_path_parse( cfg_parse_fn_args const* );
static void   ignore_paths_parse( cfg_parse_fn_args const* );
static void   ignore_paths_parse_string( cfg_parse_fn_args const* );
static void   ignore_redundant_parse( cfg_parse_fn_args const* );
static void   ignore_redundant_symbols_parse( cfg_parse_fn_args const* );
static void   ignore_redundant_symbols_parse_string( cfg_parse_fn_args const* );
static void   ignore_symbols_parse( cfg_parse_fn_args const* );
static void   ignore_symbols_parse_string( cfg_parse_fn_args const* );
static void   ignore_undefined_parse( cfg_parse_fn_args const* );
static void   ignore_undefined_symbols_parse( cfg_parse_fn_args const* );
static void   ignore_undefined_symbols_parse_string( cfg_parse_fn_args const* );
static void   ignore_unused_parse( cfg_parse_fn_args const* );
static void   ignore_unused_symbols_parse( cfg_parse_fn_args const* );
static void   ignore_unused_symbols_parse_string( cfg_parse_fn_args const* );
static void   print_invalid_value( cfg_parse_fn_args const*, toml_value const*,
                                   toml_type );
static void   root_symbols_from_parse( cfg_parse_fn_args const* );
static void   root_symbols_from_parse_string( cfg_parse_fn_args const* );
static void   root_symbols_parse( cfg_parse_fn_args const* );
static void   root_symbols_parse_string( cfg_parse_fn_args const* );
static void   stats_print( verbose_stat_ctx* );
static void   toml_value_print( toml_value const*, FILE* );

////////// local constants ////////////////////////////////////////////////////

/**
 * Configuration keys.
 */
static cfg_key const CFG_KEYS[] = {
  { "color",
    TABLE_SYMBOL_TIDY,
    &color_parse
  },

  { "error",
    TABLE_SYMBOL_TIDY,
    &error_parse
  },

  { "ignore-cxx-copy-assigns",
    TABLE_SYMBOL_TIDY | TABLE_SYMBOL,
    &ignore_cxx_copy_assigns_parse
  },

  { "ignore-cxx-copy-ctors",
    TABLE_SYMBOL_TIDY | TABLE_SYMBOL,
    &ignore_cxx_copy_ctors_parse
  },

  { "ignore-cxx-move-assigns",
    TABLE_SYMBOL_TIDY | TABLE_SYMBOL,
    &ignore_cxx_move_assigns_parse
  },

  { "ignore-cxx-move-ctors",
    TABLE_SYMBOL_TIDY | TABLE_SYMBOL,
    &ignore_cxx_move_ctors_parse
  },

  { "ignore-extern",
    TABLE_ANY,
    &ignore_extern_parse
  },

  { "ignore-extern-symbols",
    TABLE_SYMBOL_TIDY | TABLE_SOURCE,
    &ignore_extern_symbols_parse
  },

  { "ignore-forward",
    TABLE_ANY,
    &ignore_forward_parse
  },

  { "ignore-forward-symbols",
    TABLE_SYMBOL_TIDY | TABLE_SOURCE,
    &ignore_forward_symbols_parse
  },

  { "ignore-redundant",
    TABLE_ANY,
    &ignore_redundant_parse
  },

  { "ignore-redundant-symbols",
    TABLE_SYMBOL_TIDY | TABLE_SOURCE,
    &ignore_redundant_symbols_parse
  },

  { "ignore-undefined",
    TABLE_ANY,
    &ignore_undefined_parse
  },

  { "ignore-undefined-symbols",
    TABLE_SYMBOL_TIDY | TABLE_SOURCE,
    &ignore_undefined_symbols_parse
  },

  { "ignore-path",
    TABLE_SOURCE,
    &ignore_path_parse
  },

  { "ignore-paths",
    TABLE_SYMBOL_TIDY,
    &ignore_paths_parse
  },

  { "ignore-symbols",
    TABLE_SYMBOL_TIDY | TABLE_SOURCE,
    &ignore_symbols_parse
  },

  { "ignore-unused",
    TABLE_ANY,
    &ignore_unused_parse
  },

  { "ignore-unused-symbols",
    TABLE_SYMBOL_TIDY | TABLE_SOURCE,
    &ignore_unused_symbols_parse
  },

  { "root-symbols",
    TABLE_SYMBOL_TIDY | TABLE_SOURCE,
    &root_symbols_parse
  },

  { "root-symbols-from",
    TABLE_SYMBOL_TIDY,
    &root_symbols_from_parse
  },
};

/**
 * Strings for table kinds.
 */
static char const *const TABLE_KINDS[] = {
  [ TABLE_SYMBOL_TIDY ]                 = TABLE_TIDY_NAME,
  [ TABLE_SOURCE ]                      = "source",
  [ TABLE_SYMBOL ]                      = "symbol",
  [ TABLE_SYMBOL_TIDY | TABLE_SOURCE ]  = TABLE_TIDY_NAME " or source",
  [ TABLE_SYMBOL_TIDY | TABLE_SYMBOL ]  = TABLE_TIDY_NAME " or symbol",
};

////////// local variables ////////////////////////////////////////////////////

static hash_table_t cfg_ignore_path_set;  ///< Set of paths to ignore.
static hash_table_t cfg_ignore_spec_set;  ///< Set of ignore specifications.
static hash_table_t cfg_root_symbol_set;  ///< Set of root symbols.
static unsigned     error_count;          ///< Configuration file error count.
static unsigned     warning_count;        ///< Configuration file warning count.

////////// inline functions ///////////////////////////////////////////////////

/**
 * Applies the ignore overrides in \a spec to \a ignore.
 *
 * @param ignore What to ignore.
 * @param spec The cfg_ignore_spec to whose overrides to apply.  Only the bits
 * set in its \ref cfg_ignore_spec::mask "mask" are overridden: each takes its
 * value from its \ref cfg_ignore_spec::ignore "ignore".
 * @return Returns \a ignore with the bits in \a spec's mask replaced by \a
 * spec's values.  Bits in \a spec's `ignore` that are outside its mask are are
 * discarded.
 */
NODISCARD
static inline tidy_ignore ignore_apply_spec( tidy_ignore ignore,
                                             cfg_ignore_spec const *spec ) {
  return (ignore & ~spec->mask) | (spec->ignore & spec->mask);
}

/**
 * Updates \a dst_ignore with \a src_ignore.
 *
 * @param dst_ignore The tidy_ignore to be updated.
 * @param src_ignore The tidy_ignore to update with.
 * @param is_ignored Whether to ignore \a src_ignore or not.
 */
static inline void ignore_update( tidy_ignore *dst_ignore,
                                  tidy_ignore src_ignore, bool is_ignored ) {
  if ( is_ignored )
    *dst_ignore |= src_ignore;
  else
    *dst_ignore &= ~src_ignore;
}

/**
 * Updates \a spec's \ref cfg_ignore_spec::mask "mask" based on \a ignore and
 * calls ignore_update on \a spec's \ref cfg_ignore_spec::ignore "ignore".
 *
 * @param spec The cfg_ignore_spec to set the \ref cfg_ignore_spec::ignore
 * "ignore" of.
 * @param ignore What to ignore (or not).
 * @param is_ignored Whether to ignore \a ignore (or not).
 */
static inline void cfg_ignore_spec_update_ignore( cfg_ignore_spec *spec,
                                                  tidy_ignore ignore,
                                                  bool is_ignored ) {
  spec->mask |= ignore;
  ignore_update( &spec->ignore, ignore, is_ignored );
}

////////// local TOML type parsing functions //////////////////////////////////

/**
 * Parses a TOML bool value.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param rv_bool Receives the bool value.
 * @return Returns `true` only if a bool was parsed successfully.
 */
NODISCARD
static bool toml_bool_parse( cfg_parse_fn_args const *cfg, bool *rv_bool ) {
  assert( cfg != NULL );
  assert( rv_bool != NULL );

  if ( cfg->value->type != TOML_BOOL ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_BOOL );
    return false;
  }

  *rv_bool = cfg->value->b;
  return true;
}

/**
 * Parses either a TOML string value or an array of string values.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param parse_fn The parse function to use.
 *
 * @sa toml_string_parse()
 */
static void toml_string_or_string_array_parse( cfg_parse_fn_args const *cfg,
                                               cfg_parse_fn parse_fn ) {
  assert( cfg != NULL );
  assert( parse_fn != NULL );

  switch ( cfg->value->type ) {
    case TOML_STRING:
      (*parse_fn)( cfg );
      break;

    case TOML_ARRAY:
      for ( unsigned i = 0; i < cfg->value->a.size; ++i ) {
        toml_value const *const a_value = &cfg->value->a.values[i];
        if ( a_value->type != TOML_STRING ) {
          print_invalid_value( cfg, a_value, TOML_STRING );
          continue;
        }
        cfg_parse_fn_args const a_value_cfg = {
          .cfg_path = cfg->cfg_path,
          .layer_id = cfg->layer_id,
          .table = cfg->table,
          .table_kind = cfg->table_kind,
          .key = cfg->key,
          .value = a_value
        };
        (*parse_fn)( &a_value_cfg );
      } // for
      break;

    default:
      print_file_error(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col, ""
      );
      toml_value_print( cfg->value, stderr );
      EPRINTF(
        ": invalid value for \"%s\"; expected string or array\n",
        cfg->key->name
      );
      ++error_count;
  } // switch
}

/**
 * Parses a TOML string value.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param rv_string Receives a pointer to the string.
 * @return Returns `true` only if a string was parsed successfully.
 *
 * @sa toml_string_or_string_array_parse()
 */
NODISCARD
static bool toml_string_parse( cfg_parse_fn_args const *cfg,
                               char const **rv_string ) {
  assert( cfg != NULL );
  assert( rv_string != NULL );

  if ( cfg->value->type != TOML_STRING ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_STRING );
    return false;
  }

  *rv_string = cfg->value->s;
  return true;
}

////////// local functions ////////////////////////////////////////////////////

/**
 * Cleans-up all configuration data.
 */
static void cfg_cleanup( void ) {
  // LCOV_EXCL_START
  if ( IS_VERBOSE( STATISTICS ) &&
       (cfg_ignore_path_set.size > 0 ||
        cfg_ignore_spec_set.size > 0 ||
        cfg_root_symbol_set.size > 0) ) {
    verbose_print_statistics( &stats_print );
  }
  // LCOV_EXCL_STOP

  ht_table_cleanup(
    &cfg_ignore_path_set,
    POINTER_CAST( ht_free_fn_t, &cfg_ignore_path_cleanup )
  );
  ht_table_cleanup(
    &cfg_ignore_spec_set,
    POINTER_CAST( ht_free_fn_t, &cfg_ignore_spec_cleanup )
  );
  ht_table_cleanup(
    &cfg_root_symbol_set,
    POINTER_CAST( ht_free_fn_t, &cfg_root_symbol_cleanup )
  );
}

/**
 * Finds and opens the configuration file.
 *
 * @remarks
 * @parblock
 * Configuration files are opened (if they exist) in this order:
 *
 *  1. The path given as the value for either the `--config` or `-c` command-
 *     line option.  (If specified, this path _must_ exist.)
 *  2. `$PWD/symbol-tidy.toml`.
 *  3. `$XDG_CONFIG_HOME/symbol-tidy/config.toml`.  If `XDG_CONFIG_HOME` is
 *     unset or empty, it defaults to `~/.config`.
 *  4. For each _path_ in a colon separated list of paths in `XDG_CONFIG_DIRS`,
 *     the first of <i>path</i><tt>/symbol-tidy/config.toml</tt> to exist and
 *     be readable.  If `XDG_CONFIG_DIRS` is unset or empty, it defaults to
 *     `/etc/xdg`.
 * @endparblock
 *
 * @param cfg_path The configuration file path.  May be NULL.
 * @param rv_path_buf A path to receive the path of the configuration file that
 * was found, if any.
 * @return Returns the `FILE*` for the configuration file if found or NULL if
 * not.
 */
NODISCARD
static FILE* cfg_file_find( char const *cfg_path, strbuf_t *rv_path_buf ) {
  assert( rv_path_buf != NULL );

  // This must be incremented in every case below and not just once initally
  // due to the fallthroughs between cases.
  static unsigned case_num = 1;

  FILE *cfg_file = NULL;
  strbuf_t path_buf = STRBUF_INIT();

  switch ( case_num ) {
    case 1:
      // Try --config/-c command-line option.
      ++case_num;
      cfg_file = cfg_open( cfg_path, CFG_OPT_ERROR_IS_FATAL );
      if ( cfg_file != NULL ) {
        strbuf_puts( &path_buf, cfg_path );
        break;
      }
      FALLTHROUGH;

    case 2:
      // Try $PWD/symbol-tidy.toml.
      ++case_num;
      size_t cwd_path_len;
      char const *const cwd_path = path_cwd( &cwd_path_len );
      strbuf_reset( &path_buf );
      strbuf_putsn( &path_buf, cwd_path, cwd_path_len );
      strbuf_paths( &path_buf, PACKAGE ".toml" );
      cfg_file = cfg_open( path_buf.str, CFG_OPT_IGNORE_ENOENT );
      if ( cfg_file != NULL )
        break;
      FALLTHROUGH;

    case 3:
      // Try $XDG_CONFIG_HOME/symbol-tidy/config.toml or
      // $HOME/.config/symbol-tidy/config.toml.
      ++case_num;
      strbuf_reset( &path_buf );
      char const *const cfg_home = null_if_empty( getenv( "XDG_CONFIG_HOME" ) );
      if ( cfg_home != NULL ) {
        strbuf_puts( &path_buf, cfg_home );
      }
      else {
        char const *const home = home_dir();
        if ( home != NULL ) {
          strbuf_puts( &path_buf, home );
          strbuf_paths( &path_buf, ".config" );
        }
      }
      if ( path_buf.len > 0 ) {
        strbuf_paths( &path_buf, PACKAGE );
        strbuf_paths( &path_buf, "config.toml" );
        cfg_file = cfg_open( path_buf.str, CFG_OPT_IGNORE_ENOENT );
        if ( cfg_file != NULL )
          break;
      }
      FALLTHROUGH;

    case 4:
      // Try $XDG_CONFIG_DIRS/symbol-tidy/config.toml or
      // /etc/xdg/symbol-tidy/config.toml.
      ++case_num;
      char const *cfg_dirs = null_if_empty( getenv( "XDG_CONFIG_DIRS" ) );
      if ( cfg_dirs == NULL ) {
        if ( (opt_test & TIDY_TEST_NO_ETC_XDG) != TIDY_TEST_NONE )
          break;
        cfg_dirs = "/etc/xdg";          // LCOV_EXCL_LINE
      }
      for (;;) {
        char const *const next_sep = strchr( cfg_dirs, ':' );
        size_t const dir_len = next_sep != NULL ?
          STATIC_CAST( size_t, next_sep - cfg_dirs ) :
          strlen( cfg_dirs );
        if ( dir_len > 0 ) {
          strbuf_reset( &path_buf );
          strbuf_putsn( &path_buf, cfg_dirs, dir_len );
          strbuf_paths( &path_buf, PACKAGE );
          strbuf_paths( &path_buf, "config.toml" );
          cfg_file = cfg_open( path_buf.str, CFG_OPT_IGNORE_ENOENT );
          if ( cfg_file != NULL )
            break;
        }
        if ( next_sep == NULL )
          break;
        cfg_dirs = next_sep + 1;
      } // for
  } // switch

  if ( cfg_file != NULL )
    *rv_path_buf = path_buf;
  else
    strbuf_cleanup( &path_buf );
  return cfg_file;
}

/**
 * Cleans-up an cfg_ignore_path.
 *
 * @param path The cfg_ignore_path to clean-up.
 */
static void cfg_ignore_path_cleanup( cfg_ignore_path *path ) {
  if ( path != NULL )
    FREE( path->path );
}

/**
 * Cleans-up an cfg_ignore_spec.
 *
 * @param spec The cfg_ignore_spec to clean-up.
 */
static void cfg_ignore_spec_cleanup( cfg_ignore_spec *spec ) {
  if ( spec != NULL ) {
    FREE( spec->sym_name );
    FREE( spec->path );
  }
}

/**
 * Compares two \ref cfg_ignore_spec objects.
 *
 * @remarks
 * @parblock
 * Two cfg_ignore_spec objects compare equal only if their \ref
 * cfg_ignore_spec::in_any_cxx_scope "in_any_cxx_scope" values match and:
 *
 *  + If both are true, then their unqualified names must match; or:
 *  + If both are false, then their qualified names must match.
 *
 * Additionally, their \ref cfg_ignore_spec::path "paths" must match where a
 * NULL path equals only another NULL path (and not any path).
 * @endparblock
 *
 * @param i_spec The first cfg_ignore_spec.
 * @param j_spec The second cfg_ignore_spec.
 * @return Returns a number less than 0, 0, or greater than 0 if \a i_spec is
 * less than, equal to, or greater than \a j_spec, respectively.
 */
static int cfg_ignore_spec_cmp( cfg_ignore_spec const *i_spec,
                                cfg_ignore_spec const *j_spec ) {
  assert( i_spec != NULL );
  assert( j_spec != NULL );

  int cmp = i_spec->in_any_cxx_scope - j_spec->in_any_cxx_scope;
  if ( cmp != 0 )
    return cmp;

  cmp = i_spec->in_any_cxx_scope ?
    cxx_unqual_strcmp( i_spec->sym_name, j_spec->sym_name ) :
    str_null_cmp( i_spec->sym_name, j_spec->sym_name );
  if ( cmp != 0 )
    return cmp;

  return str_null_cmp( i_spec->path, j_spec->path );
}

/**
 * Dumps \a spec.
 *
 * @param spec The cfg_ignore_spec to dump.
 */
static void cfg_ignore_spec_dump( cfg_ignore_spec const *spec ) {
  assert( spec != NULL );

  typedef struct ignore_name_map ignore_name_map;
  struct ignore_name_map {
    tidy_ignore   ignore;
    char const   *ignore_str;
  };

  static ignore_name_map const IGNORE_NAME_MAP[] = {
    { TIDY_IGNORE_CXX_COPY_CTOR,    "cxx-copy-ctor"   },
    { TIDY_IGNORE_CXX_COPY_ASSIGN,  "cxx-copy-assign" },
    { TIDY_IGNORE_CXX_MOVE_CTOR,    "cxx-move-ctor"   },
    { TIDY_IGNORE_CXX_MOVE_ASSIGN,  "cxx-move-assign" },
    { TIDY_IGNORE_EXTERN,           "extern"          },
    { TIDY_IGNORE_FORWARD,          "forward"         },
    { TIDY_IGNORE_REDUNDANT,        "redundant"       },
    { TIDY_IGNORE_UNDEFINED,        "undefined"       },
    { TIDY_IGNORE_UNUSED,           "unused"          },
  };

  verbose_printf( "  \"" );
  if ( spec->sym_name == NULL ) {
    putchar( '*' );
  }
  else {
    if ( spec->in_any_cxx_scope )
      PUTS( "*::" );
    fputs_escaped( spec->sym_name, stdout );
  }
  putchar( '"' );

  if ( spec->mask == TIDY_IGNORE_ALL && spec->ignore == TIDY_IGNORE_ALL ) {
    PUTS( " all" );
  }
  else {
    FOREACH_ARRAY_ELEMENT( ignore_name_map, map, IGNORE_NAME_MAP ) {
      if ( (spec->mask & map->ignore) != 0 ) {
        printf(
          " %c%s",
          (spec->ignore & map->ignore) != 0 ? '+' : '-', map->ignore_str
        );
      }
    } // for
  }

  if ( spec->path != NULL )
    printf( " @ \"%s\"", spec->path );
  putchar( '\n' );
}

/**
 * Calculates the hash of \a spec.
 *
 * @param spec The cfg_ignore_spec to hash.
 * @return Returns said hash.
 */
NODISCARD
static ht_hash_val_t cfg_ignore_spec_hash( cfg_ignore_spec const *spec ) {
  if ( spec->sym_name != NULL )
    return STATIC_CAST( ht_hash_val_t, fnv1a_str( spec->sym_name ) );
  assert( spec->path != NULL );
  return STATIC_CAST( ht_hash_val_t, fnv1a_str( spec->path ) );
}

/**
 * Dumps all ignore specifications.
 */
static void cfg_ignore_spec_set_dump( void ) {
  if ( cfg_ignore_spec_set.size == 0 )
    return;

  array_t cfg_ignore_spec_array = ARRAY_INIT( sizeof(cfg_ignore_spec) );
  array_reserve( &cfg_ignore_spec_array, cfg_ignore_spec_set.size );

  ht_iterator_t it;
  ht_iterator_init( &it, &cfg_ignore_spec_set );
  for ( cfg_ignore_spec const *spec; (spec = ht_iterator_next( &it )) != NULL; )
    *(cfg_ignore_spec*)array_push_back( &cfg_ignore_spec_array ) = *spec;

  array_qsort(
    &cfg_ignore_spec_array,
    POINTER_CAST( array_cmp_fn_t, &cfg_ignore_spec_cmp )
  );

  verbose_new_section( /*printed_header=*/NULL );
  verbose_printf( "configuration ignore specifications:\n" );
  for ( size_t i = 0; i < cfg_ignore_spec_array.len; ++i ) {
    cfg_ignore_spec const *const spec =
      array_at_nc( &cfg_ignore_spec_array, i );
    cfg_ignore_spec_dump( spec );
  } // for

  array_cleanup( &cfg_ignore_spec_array, /*free_fn=*/NULL );
}

/**
 * Attempts to find the cfg_key having \a key_name.
 *
 * @param key_name The name of the configuration key to find.
 * @return Returns a pointer to the corresponding cfg_key or NULL if \a
 * key_name does not correspond to a cfg_key.
 */
NODISCARD
static cfg_key const* cfg_key_find( char const *key_name ) {
  assert( key_name != NULL );

  // For such a small set, linear search is good enough.
  FOREACH_ARRAY_ELEMENT( cfg_key, key, CFG_KEYS ) {
    if ( strcmp( key_name, key->name ) == 0 )
      return key;
  } // for

  return NULL;
}

/**
 * Tries to open a configuration file given by \a cfg_path.
 *
 * @param cfg_path The configuration file path.  May be NULL.
 * @param opts The configuration options, if any.
 * @return Returns a `FILE*` to the open file upon success or NULL upon either
 * error or if \a cfg_path is NULL.
 */
NODISCARD
static FILE* cfg_open( char const *cfg_path, cfg_opts opts ) {
  if ( cfg_path == NULL )
    return NULL;

  static char const FOPEN_FAILED[] = "fopen failed";

  FILE *const cfg_file = fopen( cfg_path, "r" );
  bool const  ok = cfg_file != NULL;
  static bool printed_configuration_header;

  if ( IS_VERBOSE( CFG_FILE_PATHS ) ) {
    // LCOV_EXCL_START: configuration paths are absolute
    if ( verbose_new_section( &printed_configuration_header ) )
      verbose_printf( "configuration files:\n" );
    verbose_printf(
      "  \"%s\": %s\n",
      cfg_path, ok ? "OK" : tidy_strerror( FOPEN_FAILED )
    );
    fflush( stdout );
    // LCOV_EXCL_STOP
  }

  if ( !ok ) {
    switch ( errno ) {
      case ENOENT:
        if ( (opts & CFG_OPT_IGNORE_ENOENT) != 0 )
          break;
        FALLTHROUGH;
      default:
        if ( (opts & CFG_OPT_ERROR_IS_FATAL) != 0 ) {
          print_file_error( cfg_path, 0, 0,
            "%s\n", tidy_strerror( FOPEN_FAILED )
          );
          exit( EX_NOINPUT );
        }
        print_file_warning( cfg_path, 0, 0,
          "%s\n", tidy_strerror( FOPEN_FAILED )
        );
        ++warning_count;
        break;
    } // switch
  }

  return cfg_file;
}

/**
 * Parses a configuration file.
 *
 * @param cfg_path The configurarion file path.
 * @param cfg_file The `FILE*` corresponding to \a cfg_path.
 * @param layer_id Current configuration file layer.
 */
static void cfg_parse( char const *cfg_path, FILE *cfg_file,
                       unsigned layer_id ) {
  assert( cfg_path != NULL );
  assert( cfg_file != NULL );

  toml_file toml;
  toml_file_init( &toml, cfg_file );

  toml_table table;
  toml_table_init( &table );

  while ( toml_table_next( &toml, &table ) ) {
    if ( table.key.name == NULL ) {
      print_file_error(
        cfg_path, toml.loc.line, 1,
        "required table header missing\n"
      );
      ++error_count;
      continue;
    }
    if ( toml_table_empty( &table ) ) {
      print_file_warning(
        cfg_path, table.key.loc.line, table.key.loc.col,
        "\"%s\": empty table\n", table.key.name
      );
      ++warning_count;
      continue;
    }

    cfg_table_kind table_kind;
    if ( strcmp( table.key.name, TABLE_TIDY_NAME ) == 0 ) {
      table_kind = TABLE_SYMBOL_TIDY;
    }
    else {
      char const *const ext = path_ext( table.key.name );
      if ( ext != NULL ) {
        table_kind = TABLE_SOURCE;
      }
      else {
        char const *const cxx_bad_char = cxx_name_check( table.key.name );
        if ( cxx_bad_char != NULL ) {
          print_file_error(
            cfg_path, table.key.loc.line, table.key.loc.col,
            "\"%s\": invalid C/C++ name: '%c': unexpected character\n",
            table.key.name,
            *cxx_bad_char
          );
          ++error_count;
          continue;
        }
        table_kind = TABLE_SYMBOL;
      }
    }

    toml_iterator it;
    toml_iterator_init( &it, &table );
    for ( toml_key_value const *kv;
          (kv = toml_iterator_next( &it )) != NULL; ) {
      cfg_key const *const found_key = cfg_key_find( kv->key.name );
      if ( found_key == NULL ) {
        print_file_error(
          cfg_path, kv->key.loc.line, kv->key.loc.col,
          "\"%s\": unknown key\n", kv->key.name
        );
        ++error_count;
        continue;
      }

      if ( (found_key->ok_table_kinds & table_kind) == 0 ) {
        print_file_error(
          cfg_path, kv->key.loc.line, kv->key.loc.col,
          "\"%s\": key not allowed in %s table; allowed only in %s table%s\n",
          found_key->name,
          TABLE_KINDS[ table_kind ],
          TABLE_KINDS[ found_key->ok_table_kinds ],
          is_1_bit( found_key->ok_table_kinds ) ? "" : "s"
        );
        ++error_count;
        continue;
      }

      cfg_parse_fn_args const cfg = {
        .cfg_path = cfg_path,
        .layer_id = layer_id,
        .table = &table,
        .table_kind = table_kind,
        .key = &kv->key,
        .value = &kv->value
      };
      (*found_key->parse_fn)( &cfg );
    } // for
  } // while

  toml_table_cleanup( &table );

  if ( toml.error ) {
    print_file_error(
      cfg_path, toml.loc.line, toml.loc.col,
      "%s\n", toml_error_msg( &toml )
    );
    ++error_count;
  }

  toml_file_cleanup( &toml );

  if ( warning_count > 0 || error_count > 0 ) {
    EPRINTF( "%s: ", prog_name );
    if ( warning_count > 0 )
      EPRINTF( "%u warning%s", warning_count, plural_s( warning_count ) );
    if ( error_count > 0 ) {
      if ( warning_count > 0 )
        EPUTS( " and " );
      EPRINTF( "%u error%s", error_count, plural_s( error_count ) );
    }
    EPUTS( " generated\n" );
    if ( error_count > 0 )
      exit( EX_CONFIG );
  }
}

/**
 * Reads configuration files, if any.
 */
static void cfg_read_files( void ) {
  typedef struct cfg_file cfg_file;

  struct cfg_file {
    FILE *file;                         ///< Configuration file.
    char *path;                         ///< Path of file.
  };

  cfg_file cfg_layer[ CFG_LAYER_MAX ];
  unsigned cfg_layer_count = 0;

  strbuf_t path_buf = STRBUF_INIT();
  do {
    FILE *const file = cfg_file_find( opt_config_path, &path_buf );
    if ( file == NULL )
      break;
    assert( cfg_layer_count < ARRAY_SIZE( cfg_layer ) );
    cfg_layer[ cfg_layer_count++ ] = (cfg_file){
      .file = file,
      .path = strbuf_take( &path_buf )
    };
  } while ( opt_config_layers );
  strbuf_cleanup( &path_buf );

  for ( unsigned layer_id = cfg_layer_count; layer_id-- > 0; ) {
    cfg_file *const layer = &cfg_layer[ layer_id ];
    cfg_parse( layer->path, layer->file, layer_id );
    fclose( layer->file );
    free( layer->path );
    warning_count = 0;
  } // for
}

/**
 * Cleans-up a cfg_root_symbol.
 *
 * @param rsym The cfg_root_symbol to clean-up.
 */
static void cfg_root_symbol_cleanup( cfg_root_symbol *rsym ) {
  if ( rsym != NULL ) {
    FREE( rsym->sym_name );
    FREE( rsym->path );
  }
}

/**
 * Compares two \ref cfg_root_symbol objects.
 *
 * @remarks
 * @parblock
 * Two cfg_root_symbol objects compare equal only if both their names and their
 * \ref cfg_root_symbol::path "paths" match where a NULL name or path equals
 * only another NULL name or path (and not any name or path).  Hence, this is a
 * strict total order that is also suitable for sorting.
 *
 * Because of that, cfg_symbol_is_root() must look for each kind of root symbol
 * separately.
 * @endparblock
 *
 * @param i_rsym The first cfg_root_symbol.
 * @param j_rsym The second cfg_root_symbol.
 * @return Returns a number less than 0, 0, or greater than 0 if \a i_rsym is
 * less than, equal to, or greater than \a j_rsym, respectively.
 */
static int cfg_root_symbol_cmp( cfg_root_symbol const *i_rsym,
                                cfg_root_symbol const *j_rsym ) {
  assert( i_rsym != NULL );
  assert( j_rsym != NULL );

  int const cmp = str_null_cmp( i_rsym->sym_name, j_rsym->sym_name );
  return cmp != 0 ? cmp: str_null_cmp( i_rsym->path, j_rsym->path );
}

/**
 * Calculates the hash of \a rsym.
 *
 * @param rsym The cfg_root_symbol to hash.
 * @return Returns said hash.
 */
static fnv1a_t cfg_root_symbol_hash( cfg_root_symbol const *rsym ) {
  if ( rsym->sym_name != NULL )
    return fnv1a_str( rsym->sym_name );
  assert( rsym->path != NULL );
  return fnv1a_str( rsym->path );
}

/**
 * Dumps all root symbols.
 */
static void cfg_root_symbol_set_dump( void ) {
  if ( cfg_root_symbol_set.size == 0 )
    return;

  array_t cfg_root_symbol_array = ARRAY_INIT( sizeof(cfg_root_symbol) );
  array_reserve( &cfg_root_symbol_array, cfg_root_symbol_set.size );

  ht_iterator_t it;
  ht_iterator_init( &it, &cfg_root_symbol_set );
  for ( cfg_root_symbol const *rsym; (rsym = ht_iterator_next( &it )) != NULL; )
    *(cfg_root_symbol*)array_push_back( &cfg_root_symbol_array ) = *rsym;

  array_qsort(
    &cfg_root_symbol_array,
    POINTER_CAST( array_cmp_fn_t, &cfg_root_symbol_cmp )
  );

  verbose_new_section( /*printed_header=*/NULL );
  verbose_printf( "configuration root symbols:\n" );
  for ( size_t i = 0; i < cfg_root_symbol_array.len; ++i ) {
    cfg_root_symbol const *const rsym =
      array_at_nc( &cfg_root_symbol_array, i );
    verbose_printf( "  \"" );
    if ( rsym->sym_name == NULL )
      putchar( '*' );
    else
      fputs_escaped( rsym->sym_name, stdout );
    putchar( '"' );
    if ( rsym->path != NULL )
      printf( " @ \"%s\"", rsym->path );
    putchar( '\n' );
  } // for

  array_cleanup( &cfg_root_symbol_array, /*free_fn=*/NULL );
}

/**
 * Gets the full path of the user's home directory.
 *
 * @return Returns said directory or NULL if it is not obtainable.
 */
NODISCARD
static char const* home_dir( void ) {
  static char const *home;

  RUN_ONCE {
    if ( (opt_test & TIDY_TEST_NO_HOME) == TIDY_TEST_NONE ) {
      home = null_if_empty( getenv( "HOME" ) );
#if HAVE_GETEUID && HAVE_GETPWUID && HAVE_STRUCT_PASSWD_PW_DIR
      if ( home == NULL ) {
        // LCOV_EXCL_START
        struct passwd const *const pw = getpwuid( geteuid() );
        if ( pw != NULL )
          home = null_if_empty( pw->pw_dir );
        // LCOV_EXCL_STOP
      }
#endif /* HAVE_GETEUID && && HAVE_GETPWUID && HAVE_STRUCT_PASSWD_PW_DIR */
    }
  }

  return home;
}

/**
 * Attempts to find a cfg_ignore_spec having \a sym_name, \a in_any_cxx_scope,
 * and \a path: if found, applies what that specification ignores to \a ignore.
 *
 * @param ignore What to ignore initially.  If a cfg_ignore_spec is found, \a
 * ignore has what the specification ignores applied.
 * @param sym_name A symbol's name to look for, if any.
 * @param in_any_cxx_scope Ignore \a sym_name in any C++ scope?
 * @param path A path to look for, if any.
 */
static void ignore_apply_found_spec( tidy_ignore *ignore, char const *sym_name,
                                     bool in_any_cxx_scope, char const *path ) {
  assert( ignore != NULL );
  assert( sym_name != NULL || path != NULL );

  cfg_ignore_spec const find_spec = {
    .sym_name = sym_name,
    .in_any_cxx_scope = in_any_cxx_scope,
    .path = path
  };
  ht_entry_t const *const entry =
    ht_table_find( &cfg_ignore_spec_set, &find_spec );
  if ( entry != NULL ) {
    cfg_ignore_spec const *const found_spec = HT_DINT( entry );
    *ignore = ignore_apply_spec( *ignore, found_spec );
  }
}

/**
 * Adds a new symbol and/or path to ignore (or not).
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param ignore What to ignore (or not).
 * @param sym_name A symbol's name to ignore; if NULL, all symbols in \a path.
 * @param path A path to ignore; if NULL, \a sym_name in any path.
 * @param is_ignored Whether to ignore \a ignore it (or not).
 */
static void ignore_spec_add( cfg_parse_fn_args const *cfg, tidy_ignore ignore,
                             char const *sym_name, char const *path,
                             bool is_ignored ) {
  assert( cfg != NULL );
  assert( sym_name != NULL || path != NULL );

  char const *const orig_sym_name = sym_name;

  bool in_any_cxx_scope = false;
  if ( sym_name != NULL && STRNCMPLIT( sym_name, ANY_CXX_SCOPE_PREFIX ) == 0 ) {
    //
    // The .sym_name field needs to be just the name without the *:: so it will
    // have the same hash as the plain name.
    //
    sym_name += STRLITLEN( ANY_CXX_SCOPE_PREFIX );
    if ( strchr( sym_name, ':' ) != NULL ) {
      print_file_error(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
        "\"%s\": \"" ANY_CXX_SCOPE_PREFIX "\" can be used"
        " only with an unqualified name\n",
        orig_sym_name
      );
      ++error_count;
      return;
    }
    in_any_cxx_scope = true;
  }

  cfg_ignore_spec new_spec = {
    .sym_name = sym_name,
    .in_any_cxx_scope = in_any_cxx_scope,
    .path = path,
    .last_mod_layer_id = cfg->layer_id
  };
  cfg_ignore_spec_update_ignore( &new_spec, ignore, is_ignored );

  ht_insert_rv_t const hti =
    ht_table_insert( &cfg_ignore_spec_set, &new_spec, sizeof new_spec );
  cfg_ignore_spec *const spec = HT_DINT( hti.entry );

  if ( hti.inserted ) {
    if ( sym_name != NULL )
      spec->sym_name = strdup_or_exit( sym_name );
    if ( path != NULL )
      spec->path = strdup_or_exit( path );
    return;
  }

  if ( spec->last_mod_layer_id == cfg->layer_id && is_ignored &&
       sym_name != NULL && is_0n_bit_only_in_set( ignore, spec->ignore ) ) {
    //
    // The symbol is already being ignored for everything requested.
    //
    print_file_warning(
      cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
      "\"%s\" already ignored\n", orig_sym_name
    );
    ++warning_count;
  }

  cfg_ignore_spec_update_ignore( spec, ignore, is_ignored );
  spec->last_mod_layer_id = cfg->layer_id;
}

/**
 * Prints an error message saying that \a value is invalid.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param value The toml_value to use.  If NULL, then \a cfg's \ref
 * cfg_parse_fn_args::value "value" is used instead.
 * @param expected The expected type.  If not equal to \a value's type, then
 * <tt>&quot;; expected </tt><i>type</i><tt>&quot;</tt> is printed followed by
 * a newline; otherwise no newline is printed.
 *
 * @note \ref error_count is incremented.
 */
static void print_invalid_value( cfg_parse_fn_args const *cfg,
                                 toml_value const *value, toml_type expected ) {
  assert( cfg != NULL );
  if ( value == NULL )
    value = cfg->value;

  print_file_error( cfg->cfg_path, value->loc.line, value->loc.col, "" );
  toml_value_print( value, stderr );
  EPRINTF( ": invalid value for \"%s\"", cfg->key->name );
  if ( value->type != expected )
    EPRINTF( "; expected %s\n", toml_type_name( expected ) );

  ++error_count;
}

// LCOV_EXCL_START
/**
 * Prints statistics if requested.
 *
 * @param vsc The verbose_stat_ctx to use.
 */
static void stats_print( verbose_stat_ctx *vsc ) {
  verbose_statf( vsc, "ignore-path set:\n" );
  verbose_statf( vsc,
    "ips-load-factor = " TIDY_STAT_LF_FMT "\n",
    ht_table_load_factor( &cfg_ignore_path_set )
  );
  verbose_statf( vsc, "ips-size = %u\n", cfg_ignore_path_set.size );

  verbose_statf( vsc, "ignore-specification set:\n" );
  verbose_statf( vsc,
    "iss-load-factor = " TIDY_STAT_LF_FMT "\n",
    ht_table_load_factor( &cfg_ignore_spec_set )
  );
  verbose_statf( vsc, "iss-size = %u\n", cfg_ignore_spec_set.size );

  verbose_statf( vsc, "root-symbol set:\n" );
  verbose_statf( vsc,
    "rss-load-factor = " TIDY_STAT_LF_FMT "\n",
    ht_table_load_factor( &cfg_root_symbol_set )
  );
  verbose_statf( vsc, "rss-size = %u\n", cfg_root_symbol_set.size );
}
// LCOV_EXCL_STOP

/**
 * Prints a TOML value.
 *
 * @param value The toml_value to print.
 * @param fout The `FILE` to print to.
 */
static void toml_value_print( toml_value const *value, FILE *fout ) {
  assert( value != NULL );

  switch ( value->type ) {
    case TOML_BOOL:
      fprintf( fout, "\"%s\"", value->b ? "true" : "false" );
      break;
    case TOML_INT:
      fprintf( fout, "\"%ld\"", value->i );
      break;
    case TOML_STRING:
      fprintf( fout, "\"%s\"", value->s );
      break;
    case TOML_ARRAY:
      fputs( "array", fout );
      break;
  } // switch
}

////////// local configutation key parsing helper functions ///////////////////

/**
 * Parses a TOML bool value into an ignore specification.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param ignore What to ignore.
 */
static void ignore_bool_parse( cfg_parse_fn_args const *cfg,
                               tidy_ignore ignore ) {
  bool value;
  if ( !toml_bool_parse( cfg, &value ) )
    return;

  char const *sym_name = NULL, *path = NULL;

  switch ( cfg->table_kind ) {
    case TABLE_SYMBOL_TIDY:
      ignore_update( &opt_ignore, ignore, value );
      return;
    case TABLE_SOURCE:
      path = path_no_dot_slash( cfg->table->key.name );
      break;
    case TABLE_SYMBOL:
      sym_name = cfg->table->key.name;
      break;
  } // switch

  ignore_spec_add( cfg, ignore, sym_name, path, value );
}

/**
 * Parses a TOML string value into an ignore specification.
 *
 * @param cfg The cfg_parse_fn_args to use.
 * @param ignore What to ignore.
 */
static void ignore_string_parse( cfg_parse_fn_args const *cfg,
                                 tidy_ignore ignore ) {
  assert( cfg != NULL );
  assert( cfg->value->type == TOML_STRING );

  char const *path = NULL;

  switch ( cfg->table_kind ) {
    case TABLE_SYMBOL_TIDY:
      break;
    case TABLE_SOURCE:
      path = path_no_dot_slash( cfg->table->key.name );
      break;
    case TABLE_SYMBOL:
      unreachable();
  } // switch

  ignore_spec_add( cfg, ignore, cfg->value->s, path, true );
}

////////// local configutation key parsing functions //////////////////////////

/**
 * Parses the value of an `"color"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void color_parse( cfg_parse_fn_args const *cfg ) {
  char const *string_value;
  if ( !toml_string_parse( cfg, &string_value ) )
    return;
  if ( option_is_set( COPT(COLOR) ) )
    return;                             // LCOV_EXCL_LINE
  if ( !opt_color_parse( string_value ) ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_STRING );
    EPUTS(
      "; must be one of "
      "\"always\", \"auto\", \"isatty\", \"never\", "
      "\"not_file\", \"not_isreg\", or \"tty\"\n"
    );
    return;
  }
}

/**
 * Parses the value of a `"error"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void error_parse( cfg_parse_fn_args const *cfg ) {
  char const *string_value;
  if ( !toml_string_parse( cfg, &string_value ) )
    return;
  if ( option_is_set( COPT(ERROR) ) )
    return;                             // LCOV_EXCL_LINE
  if ( !opt_error_parse( string_value ) ) {
    print_invalid_value( cfg, /*value=*/NULL, TOML_STRING );
    EPUTS( "; must be one of \"always\", \"never\", or \"violations\"\n" );
  }
}

/**
 * Parses the value of an `"ignore-cxx-copy-assign"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static
void ignore_cxx_copy_assigns_parse( cfg_parse_fn_args const *cfg ) {
  ignore_bool_parse( cfg, TIDY_IGNORE_CXX_COPY_ASSIGN );
}

/**
 * Parses the value of an `"ignore-cxx-copy-ctors"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_cxx_copy_ctors_parse( cfg_parse_fn_args const *cfg ) {
  ignore_bool_parse( cfg, TIDY_IGNORE_CXX_COPY_CTOR );
}

/**
 * Parses the value of an `"ignore-cxx-move-assign"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_cxx_move_assigns_parse( cfg_parse_fn_args const *cfg ) {
  ignore_bool_parse( cfg, TIDY_IGNORE_CXX_MOVE_ASSIGN );
}

/**
 * Parses the value of an `"ignore-cxx-move-ctors"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_cxx_move_ctors_parse( cfg_parse_fn_args const *cfg ) {
  ignore_bool_parse( cfg, TIDY_IGNORE_CXX_MOVE_CTOR );
}

/**
 * Parses the value of an `"ignore-extern"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_extern_parse( cfg_parse_fn_args const *cfg ) {
  ignore_bool_parse( cfg, TIDY_IGNORE_EXTERN );
}

/**
 * Parses the value of an `"ignore-extern-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_extern_symbols_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse(
    cfg, &ignore_extern_symbols_parse_string
  );
}

/**
 * Parses a single string value of an `"ignore-extern-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_extern_symbols_parse()
 */
static
void ignore_extern_symbols_parse_string( cfg_parse_fn_args const *cfg ) {
  ignore_string_parse( cfg, TIDY_IGNORE_EXTERN );
}

/**
 * Parses the value of an `"ignore-forward"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_forward_parse( cfg_parse_fn_args const *cfg ) {
  ignore_bool_parse( cfg, TIDY_IGNORE_FORWARD );
}

/**
 * Parses the value of an `"ignore-forward-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_forward_symbols_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse(
    cfg, &ignore_forward_symbols_parse_string
  );
}

/**
 * Parses a single string value of an `"ignore-forward-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_forward_symbols_parse()
 */
static
void ignore_forward_symbols_parse_string( cfg_parse_fn_args const *cfg ) {
  ignore_string_parse( cfg, TIDY_IGNORE_FORWARD );
}

/**
 * Parses the value of an `"ignore-redundant"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_redundant_parse( cfg_parse_fn_args const *cfg ) {
  ignore_bool_parse( cfg, TIDY_IGNORE_REDUNDANT );
}

/**
 * Parses the value of an `"ignore-redundant-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_redundant_symbols_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse(
    cfg, &ignore_redundant_symbols_parse_string
  );
}

/**
 * Parses a single string value of an `"ignore-redundant-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_redundant_symbols_parse()
 */
static
void ignore_redundant_symbols_parse_string( cfg_parse_fn_args const *cfg ) {
  ignore_string_parse( cfg, TIDY_IGNORE_REDUNDANT );
}

/**
 * Parses the value of an `"ignore-undefined"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_undefined_parse( cfg_parse_fn_args const *cfg ) {
  ignore_bool_parse( cfg, TIDY_IGNORE_UNDEFINED );
}

/**
 * Parses the value of an `"ignore-undefined-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_undefined_symbols_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse(
    cfg, &ignore_undefined_symbols_parse_string
  );
}

/**
 * Parses a single string value of an `"ignore-undefined-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_undefined_symbols_parse()
 */
static
void ignore_undefined_symbols_parse_string( cfg_parse_fn_args const *cfg ) {
  ignore_string_parse( cfg, TIDY_IGNORE_UNDEFINED );
}

/**
 * Parses the value of an `"ignore-path"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_path_parse( cfg_parse_fn_args const *cfg ) {
  ignore_bool_parse( cfg, TIDY_IGNORE_ALL );
}

/**
 * Parses the value of an `"ignore-paths"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_paths_parse_string()
 */
static void ignore_paths_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse( cfg, &ignore_paths_parse_string );
}

/**
 * Parses a single string value of an `"ignore-paths"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_paths_parse()
 */
static void ignore_paths_parse_string( cfg_parse_fn_args const *cfg ) {
  assert( cfg != NULL );
  assert( cfg->value->type == TOML_STRING );

  char const *const path = path_no_dot_slash( cfg->value->s );
  cfg_ignore_path new_path = {
    .path = path,
    .last_mod_layer_id = cfg->layer_id
  };
  ht_insert_rv_t const hti = ht_table_insert(
    &cfg_ignore_path_set, &new_path, sizeof new_path
  );
  cfg_ignore_path *const ig_path = HT_DINT( hti.entry );
  if ( hti.inserted ) {
    ig_path->path = strdup_or_exit( path );
  }
  else {
    if ( ig_path->last_mod_layer_id == cfg->layer_id ) {
      print_file_warning(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
        "\"%s\" already ignored\n",
        cfg->value->s
      );
      ++warning_count;
    }
    else {
      ig_path->last_mod_layer_id = cfg->layer_id;
    }
  }
}

/**
 * Parses the value of an `"ignore-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_symbols_parse_string()
 */
static void ignore_symbols_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse( cfg, &ignore_symbols_parse_string );
}

/**
 * Parses a single string value of an `"ignore-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_symbols_parse()
 */
static void ignore_symbols_parse_string( cfg_parse_fn_args const *cfg ) {
  ignore_string_parse( cfg, TIDY_IGNORE_ALL );
}

/**
 * Parses the value of an `"ignore-unused"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_unused_parse( cfg_parse_fn_args const *cfg ) {
  ignore_bool_parse( cfg, TIDY_IGNORE_UNUSED );
}

/**
 * Parses the value of an `"ignore-unused-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 */
static void ignore_unused_symbols_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse(
    cfg, &ignore_unused_symbols_parse_string
  );
}

/**
 * Parses a single string value of an `"ignore-unused-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa ignore_unused_symbols_parse()
 */
static
void ignore_unused_symbols_parse_string( cfg_parse_fn_args const *cfg ) {
  ignore_string_parse( cfg, TIDY_IGNORE_UNUSED );
}

/**
 * Parses the value of a `"root-symbols-from"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa root_symbols_from_parse_string()
 */
static void root_symbols_from_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse( cfg, &root_symbols_from_parse_string );
}

/**
 * Parses a single string value of an `"root-symbols-from"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa root_symbols_from_parse()
 */
static
void root_symbols_from_parse_string( cfg_parse_fn_args const *cfg ) {
  assert( cfg != NULL );
  assert( cfg->value->type == TOML_STRING );

  cfg_root_symbol new_rsym = {
    .sym_name = NULL,                   // Any name in path.
    .path = path_no_dot_slash( cfg->value->s ),
    .last_mod_layer_id = cfg->layer_id
  };
  ht_insert_rv_t const hti =
    ht_table_insert( &cfg_root_symbol_set, &new_rsym, sizeof new_rsym );
  cfg_root_symbol *const rsym = HT_DINT( hti.entry );
  if ( hti.inserted ) {
    rsym->path = strdup_or_exit( rsym->path );
  }
  else {
    if ( rsym->last_mod_layer_id == cfg->layer_id ) {
      print_file_warning(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
        "\"%s\" already rooted from\n",
        cfg->value->s
      );
      ++warning_count;
    }
    else {
      rsym->last_mod_layer_id = cfg->layer_id;
    }
  }
}

/**
 * Parses the value of an `"root-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa root_symbols_parse_string()
 */
static void root_symbols_parse( cfg_parse_fn_args const *cfg ) {
  toml_string_or_string_array_parse( cfg, &root_symbols_parse_string );
}

/**
 * Parses a single string value of an `"root-symbols"` key.
 *
 * @param cfg The cfg_parse_fn_args to use.
 *
 * @sa root_symbols_parse()
 */
static void root_symbols_parse_string( cfg_parse_fn_args const *cfg ) {
  assert( cfg != NULL );
  assert( cfg->value->type == TOML_STRING );

  cfg_root_symbol new_rsym = {
    .sym_name = cfg->value->s,
    .path = cfg->table_kind == TABLE_SYMBOL_TIDY ?
      NULL : path_no_dot_slash( cfg->table->key.name ),
    .last_mod_layer_id = cfg->layer_id
  };
  ht_insert_rv_t const hti =
    ht_table_insert( &cfg_root_symbol_set, &new_rsym, sizeof new_rsym );
  cfg_root_symbol *const rsym = HT_DINT( hti.entry );
  if ( hti.inserted ) {
    rsym->sym_name = strdup_or_exit( rsym->sym_name );
    if ( rsym->path != NULL )
      rsym->path = strdup_or_exit( rsym->path );
  }
  else {
    if ( rsym->last_mod_layer_id == cfg->layer_id ) {
      print_file_warning(
        cfg->cfg_path, cfg->value->loc.line, cfg->value->loc.col,
        "\"%s\" already rooted\n",
        cfg->value->s
      );
      ++warning_count;
    }
    else {
      rsym->last_mod_layer_id = cfg->layer_id;
    }
  }
}

////////// extern functions ///////////////////////////////////////////////////

void cfg_init( void ) {
  ASSERT_RUN_ONCE();

  ht_table_init(
    &cfg_ignore_path_set, HT_DINT, 2.0, 10,
    // See comment for cfg_ignore_path::path.
    POINTER_CAST( ht_cmp_fn_t, &str_ptr_cmp ),
    POINTER_CAST( ht_hash_fn_t, &fnv1a_str_ptr )
  );
  ht_table_init(
    &cfg_ignore_spec_set, HT_DINT, 2.0, 100,
    POINTER_CAST( ht_cmp_fn_t, &cfg_ignore_spec_cmp ),
    POINTER_CAST( ht_hash_fn_t, &cfg_ignore_spec_hash )
  );
  ht_table_init(
    &cfg_root_symbol_set, HT_DINT, 2.0, 10,
    POINTER_CAST( ht_cmp_fn_t, &cfg_root_symbol_cmp ),
    POINTER_CAST( ht_hash_fn_t, &cfg_root_symbol_hash )
  );
  ATEXIT( &cfg_cleanup );

  cfg_read_files();

  if ( IS_VERBOSE( CFG_SETTINGS ) ) {
    cfg_ignore_spec_set_dump();
    cfg_root_symbol_set_dump();
    fflush( stdout );
  }
}

bool cfg_path_is_ignored( char const *path ) {
  assert( path != NULL );
  cfg_ignore_path const find_path = { .path = path_no_dot_slash( path ) };
  ht_entry_t const *const entry =
    ht_table_find( &cfg_ignore_path_set, &find_path );
  return entry != NULL;
}

bool cfg_symbol_is_ignored( tidy_ignore ignore, char const *sym_name,
                            char const *path ) {
  assert( sym_name != NULL || path != NULL );

  if ( path != NULL )
    path = path_no_dot_slash( path );

  tidy_ignore merged_ignore = opt_ignore;
  if ( path != NULL ) {
    ignore_apply_found_spec(
      &merged_ignore, /*sym_name=*/NULL, /*in_any_cxx_scope=*/false, path
    );
  }

  if ( sym_name != NULL ) {
    char const *const unqual_name = cxx_unqual_name( sym_name );
    bool const is_name_qualified = unqual_name != sym_name;

    //
    // Apply from least to most specific so that more specific entries override
    // less specific ones ignore-bit by ignore-bit: first, entries for any
    // path; then (if there is a path) entries for that path.  For each,
    // "*::name" before the exact name.
    //
    char const *const probe_path[] = { NULL, path };
    unsigned const    probe_path_count = 1 + (path != NULL);

    for ( unsigned i = 0; i < probe_path_count; ++i ) {
      if ( is_name_qualified ) {
        ignore_apply_found_spec(
          &merged_ignore, unqual_name, /*in_any_cxx_scope=*/true, probe_path[i]
        );
      }
      ignore_apply_found_spec(
        &merged_ignore, sym_name, /*in_any_cxx_scope=*/false, probe_path[i]
      );
    } // for
  }

  return is_0n_bit_only_in_set( ignore, merged_ignore );
}

bool cfg_symbol_is_root( char const *sym_name, char const *path ) {
  assert( sym_name != NULL );
  assert( path != NULL );

  path = path_no_dot_slash( path );

  // First, try looking for the name in the symbol's path.
  cfg_root_symbol find_rsym = { .sym_name = sym_name, .path = path };
  ht_entry_t const *entry = ht_table_find( &cfg_root_symbol_set, &find_rsym );
  if ( entry != NULL )
    return true;

  // Second, try looking for the name in any path.
  find_rsym.path = NULL;
  entry = ht_table_find( &cfg_root_symbol_set, &find_rsym );
  if ( entry != NULL )
    return true;

  // Third, see if the symbol's path is a root-symbols-from path.
  find_rsym.sym_name = NULL;
  find_rsym.path = path;
  entry = ht_table_find( &cfg_root_symbol_set, &find_rsym );
  if ( entry != NULL )
    return true;

  return false;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
