#include "prototypes.h"

#ifdef ENABLE_LUA
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static lua_State *lua_state = NULL;

typedef struct lua_keybind {
    char *keystr;
    int func_ref;
    /* This shortcut record outlives the Lua binding and must be detached on cleanup. */
    keystruct *shortcut;
    struct lua_keybind *next;
} lua_keybind;

typedef struct lua_hook {
    char *event;
    int func_ref;
    struct lua_hook *next;
} lua_hook;

static lua_keybind *lua_bindings = NULL;
static lua_hook *lua_hooks = NULL;

/* Editor buffer and cursor APIs. */
/* nano.filename() -> string */
static int l_get_filename(lua_State *L) {
    if (openfile && openfile->filename && openfile->filename[0] != '\0') {
        lua_pushstring(L, openfile->filename);
    } else {
        lua_pushstring(L, "New Buffer");
    }
    return 1;
}

/* nano.lineno() -> integer */
static int l_get_lineno(lua_State *L) {
    lua_pushinteger(L, (openfile && openfile->current) ? openfile->current->lineno : 1);
    return 1;
}

/* nano.col() -> integer (1-baserad kolumn) */
static int l_get_col(lua_State *L) {
    lua_pushinteger(L, openfile ? (openfile->current_x + 1) : 1);
    return 1;
}

/* nano.modified() -> boolean */
static int l_get_modified(lua_State *L) {
    lua_pushboolean(L, openfile ? (int)openfile->modified : 0);
    return 1;
}

/* nano.status(msg) -> skriver i statusraden */
static int l_set_status(lua_State *L) {
    const char *msg = luaL_checkstring(L, 1);
    statusline(HUSH, "%s", msg);
    return 0;
}

/* nano.line() -> hämtar texten på nuvarande rad */
static int l_get_line(lua_State *L) {
    if (openfile && openfile->current && openfile->current->data) {
        lua_pushstring(L, openfile->current->data);
    } else {
        lua_pushstring(L, "");
    }
    return 1;
}

/* nano.set_line(str) -> ersätter texten på nuvarande rad (med Undo-stöd!) */
static int l_set_line(lua_State *L) {
    const char *new_text = luaL_checkstring(L, 1);
    if (!openfile || !openfile->current) {
        return 0;
    }

    add_undo(REPLACE, NULL);

    size_t old_len = strlen(openfile->current->data);
    size_t new_len = strlen(new_text);

    free(openfile->current->data);
    openfile->current->data = copy_of(new_text);

    openfile->totsize = openfile->totsize - old_len + new_len;
    if (openfile->current_x > new_len) {
        openfile->current_x = new_len;
    }
    openfile->placewewant = xplustabs();

    update_undo(REPLACE);
    set_modified();
    refresh_needed = TRUE;
    return 0;
}

/* nano.insert(str) -> infogar text vid nuvarande markörposition */
static int l_insert_text(lua_State *L) {
    const char *ins = luaL_checkstring(L, 1);
    if (!openfile || !openfile->current || !ins) {
        return 0;
    }

    size_t ins_len = strlen(ins);
    if (ins_len == 0) {
        return 0;
    }

    add_undo(REPLACE, NULL);

    char *old = openfile->current->data;
    size_t old_len = strlen(old);
    size_t pos = openfile->current_x;
    if (pos > old_len) {
        pos = old_len;
    }

    char *combined = nmalloc(old_len + ins_len + 1);
    for (size_t i = 0; i < pos; i++) {
        combined[i] = old[i];
    }
    for (size_t i = 0; i < ins_len; i++) {
        combined[pos + i] = ins[i];
    }
    for (size_t i = pos; i <= old_len; i++) {
        combined[i + ins_len] = old[i];
    }

    free(old);
    openfile->current->data = combined;
    openfile->current_x += ins_len;
    openfile->totsize += ins_len;
    openfile->placewewant = xplustabs();

    update_undo(REPLACE);
    set_modified();
    refresh_needed = TRUE;
    return 0;
}

/* Key binding API. */
/* nano.bind("M-L", function() ... end) */
static int l_bind_key(lua_State *L) {
    const char *key = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);

    /* Spara funktionen i Lua registry och få ett unikt ID */
    lua_pushvalue(L, 2);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);

    lua_keybind *kb = nmalloc(sizeof(lua_keybind));
    kb->keystr = copy_of(key);
    kb->func_ref = ref;
    kb->next = lua_bindings;
    lua_bindings = kb;
    add_to_sclist(MMAIN, kb->keystr, 0, do_nothing);
    kb->shortcut = tailsc;
    return 0;
}

/* Kallas från C när en tangent trycks i huvudloopen */
bool lua_try_execute_key(const char *keystr) {
    if (!lua_state || !keystr) {
        return false;
    }

    for (lua_keybind *kb = lua_bindings; kb != NULL; kb = kb->next) {
        if (strcasecmp(kb->keystr, keystr) == 0) {
            lua_rawgeti(lua_state, LUA_REGISTRYINDEX, kb->func_ref);
            if (lua_pcall(lua_state, 0, 0, 0) != LUA_OK) {
                statusline(ALERT, "Lua error: %s", lua_tostring(lua_state, -1));
                lua_pop(lua_state, 1);
            }
            return true;
        }
    }
    return false;
}

static int l_get_lines(lua_State *L) {
    lua_newtable(L);
    if (!openfile || !openfile->filetop) {
        return 1;
    }

    int index = 1;
    for (linestruct *line = openfile->filetop; line != NULL; line = line->next) {
        lua_pushstring(L, line->data ? line->data : "");
        lua_rawseti(L, -2, index++);
    }
    return 1;
}

static int l_get_text(lua_State *L) {
    if (!openfile || !openfile->filetop) {
        lua_pushstring(L, "");
        return 1;
    }

    luaL_Buffer b;
    luaL_buffinit(L, &b);

    for (linestruct *line = openfile->filetop; line != NULL; line = line->next) {
        if (line->data) {
            luaL_addstring(&b, line->data);
        }
        if (line->next != NULL) {
            luaL_addchar(&b, '\n');
        }
    }

    luaL_pushresult(&b);
    return 1;
}
/* nano.goto_line(lineno [, col]) -> hoppar till angiven rad och kolumn */
static int l_goto_line(lua_State *L) {
    if (!openfile) {
        return 0;
    }

    ssize_t target_line = (ssize_t)luaL_checkinteger(L, 1);
    ssize_t target_col = (ssize_t)luaL_optinteger(L, 2, 1);

    if (target_line < 1) {
        target_line = 1;
    }
    if (target_col < 1) {
        target_col = 1;
    }

    goto_line_and_column(target_line, target_col, TRUE);
    refresh_needed = TRUE;
    return 0;
}

/* nano.set_lines(table) -> ersätter hela filens rader med en Lua-tabell */
static int l_set_lines(lua_State *L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    if (!openfile) {
        return 0;
    }

    size_t count = lua_rawlen(L, 1);
    linestruct *new_top = NULL;
    linestruct *prev = NULL;
    size_t new_totsize = 0;

    /* Bygg en ny länkad lista av linestruct-noder från Lua-tabellen */
    if (count == 0) {
        new_top = make_new_node(NULL);
        new_top->data = copy_of("");
    } else {
        for (size_t i = 1; i <= count; i++) {
            lua_rawgeti(L, 1, i);
            const char *str = luaL_optstring(L, -1, "");
            linestruct *node = make_new_node(prev);
            node->data = copy_of(str);

            if (prev) {
                prev->next = node;
            } else {
                new_top = node;
            }

            prev = node;
            new_totsize += strlen(str) + 1;
            lua_pop(L, 1);
        }
    }

    /* Rensa gammal undo-historik och markeringar för att undvika hängande pekare */
#ifndef NANO_TINY
    discard_until(NULL);
    openfile->mark = NULL;
#endif

    /* Frigör de gamla raderna och koppla in de nya */
    free_lines(openfile->filetop);
    openfile->filetop = new_top;
    openfile->filebot = prev ? prev : new_top;
    openfile->edittop = new_top;
    openfile->current = new_top;
    openfile->current_x = 0;
    openfile->placewewant = 0;
    openfile->firstcolumn = 0;
    openfile->totsize = (new_totsize > 0) ? new_totsize - 1 : 0;

    renumber_from(openfile->filetop);
#ifdef ENABLE_COLOR
    for (linestruct *l = openfile->filetop; l != NULL; l = l->next) {
        free(l->multidata);
        l->multidata = NULL;
    }

    precalc_multicolorinfo();
    have_palette = FALSE;
#endif
    set_modified();
    refresh_needed = TRUE;
    return 0;
}

/* Color configuration API. */
static bool parse_lua_color(const char *str, uint32_t *out_rgb, bool *out_default, bool *out_bold) {
    *out_default = false;
    *out_bold = false;

    if (!str || str[0] == '\0' || strcasecmp(str, "normal") == 0 ||
        strcasecmp(str, "default") == 0) {
        *out_default = true;
        return true;
    }
    if (str[0] == '#' && strlen(str) == 7) {
        char *end = NULL;
        unsigned long val = strtoul(str + 1, &end, 16);
        if (end && *end == '\0') {
            *out_rgb = (uint32_t)val;
            return true;
        }
        return false;
    }
    if (str[0] == '#' && strlen(str) == 4) {
        char *end = NULL;
        unsigned long val = strtoul(str + 1, &end, 16);
        if (end && *end == '\0') {
            uint32_t r = (val >> 8) & 0xFU;
            uint32_t g = (val >> 4) & 0xFU;
            uint32_t b = val & 0xFU;
            *out_rgb = (r * 17U << 16) | (g * 17U << 8) | (b * 17U);
            return true;
        }
        return false;
    }
    bool vivid = false;
    short idx = color_to_short(str, &vivid, out_bold);
    if (idx == BAD_COLOR) {
        return false;
    }
    if (idx < 0) {
        *out_default = true;
        return true;
    }
    /* Standard 0..255 index hanteras av compat_curses */

    *out_rgb = (uint32_t)idx;
    return true;
}

static int l_set_color(lua_State *L) {
#ifdef ENABLE_COLOR
    const char *elem_name = luaL_checkstring(L, 1);
    const char *fg_str = luaL_checkstring(L, 2);
    const char *bg_str = luaL_optstring(L, 3, "normal");

    int element = -1;
    if (strcasecmp(elem_name, "titlebar") == 0) {
        element = TITLE_BAR;
    } else if (strcasecmp(elem_name, "linenumber") == 0) {
        element = LINE_NUMBER;
    } else if (strcasecmp(elem_name, "guidestripe") == 0) {
        element = GUIDE_STRIPE;
    } else if (strcasecmp(elem_name, "scrollbar") == 0) {
        element = SCROLL_BAR;
    } else if (strcasecmp(elem_name, "selected") == 0) {
        element = SELECTED_TEXT;
    } else if (strcasecmp(elem_name, "spotlighted") == 0) {
        element = SPOTLIGHTED;
    } else if (strcasecmp(elem_name, "miniinfobar") == 0) {
        element = MINI_INFOBAR;
    } else if (strcasecmp(elem_name, "promptbar") == 0) {
        element = PROMPT_BAR;
    } else if (strcasecmp(elem_name, "statusbar") == 0) {
        element = STATUS_BAR;
    } else if (strcasecmp(elem_name, "errormessage") == 0) {
        element = ERROR_MESSAGE;
    } else if (strcasecmp(elem_name, "keycombo") == 0) {
        element = KEY_COMBO;
    } else if (strcasecmp(elem_name, "functiontag") == 0) {
        element = FUNCTION_TAG;
    } else {
        return luaL_error(L, "Okänt UI-element: %s", elem_name);
    }

    uint32_t fg_rgb = 0;
    uint32_t bg_rgb = 0;
    bool fg_def = false, bg_def = false, fg_bold = false, bg_bold = false;

    if (!parse_lua_color(fg_str, &fg_rgb, &fg_def, &fg_bold)) {
        return luaL_error(L, "Ogiltig förgrundsfärg: %s", fg_str);
    }
    if (!parse_lua_color(bg_str, &bg_rgb, &bg_def, &bg_bold)) {
        return luaL_error(L, "Ogiltig bakgrundsfärg: %s", bg_str);
    }

    short pair_id = (short)(200 + element);
    if (fg_str[0] == '#' || bg_str[0] == '#') {
        /* Blandat eller rent hex-läge: om ena sidan är namngiven färg, konvertera via
        init_pair först */
        init_pair(pair_id, (fg_str[0] == '#') ? -1 : (short)fg_rgb,
                  (bg_str[0] == '#') ? -1 : (short)bg_rgb);
        compat_set_rgb_pair(pair_id, fg_rgb, fg_def, fg_str[0] == '#',
                            bg_rgb, bg_def, bg_str[0] == '#');
    } else {
        init_pair(pair_id, fg_def ? -1 : (short)fg_rgb, bg_def ? -1 : (short)bg_rgb);
    }

    interface_color_pair[element] = COLOR_PAIR(pair_id) | (fg_bold ? A_BOLD : A_NORMAL);

    if (we_are_running) {
        refresh_needed = TRUE;
        if (topwin) {
            titlebar(NULL);
        }
        if (footwin) {
            bottombars(currmenu);
        }
    }
#endif
    return 0;
}

/* Shell command API. */
/* nano.exec(cmd [, stdin_str]) -> output_str, exit_code */
static int l_exec(lua_State *L) {
    const char *cmd = luaL_checkstring(L, 1);
    size_t in_len = 0;
    const char *in_data = luaL_optlstring(L, 2, NULL, &in_len);

    int in_pipe[2];
    int out_pipe[2];
    if (pipe(in_pipe) < 0 || pipe(out_pipe) < 0) {
        return luaL_error(L, "Kunde inte skapa pipe");
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(in_pipe[0]);
        close(in_pipe[1]);
        close(out_pipe[0]);
        close(out_pipe[1]);
        return luaL_error(L, "fork() misslyckades");
    }

    if (pid == 0) {
        /* Barnprocess: koppla stdin och stdout/stderr till våra pipes */
        dup2(in_pipe[0], STDIN_FILENO);
        dup2(out_pipe[1], STDOUT_FILENO);
        dup2(out_pipe[1], STDERR_FILENO);

        close(in_pipe[0]);
        close(in_pipe[1]);
        close(out_pipe[0]);
        close(out_pipe[1]);

        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }

    /* Föräldraprocess (nano): skriv eventuell indata och stäng skriv-änden */
    close(in_pipe[0]);
    close(out_pipe[1]);

    if (in_data && in_len > 0) {
        size_t written = 0;
        while (written < in_len) {
            ssize_t n = write(in_pipe[1], in_data + written, in_len - written);
            if (n <= 0) {
                break;
            }
            written += (size_t)n;
        }
    }
    close(in_pipe[1]);

    /* Läs all utdata med Lua's dynamiska buffert */
    luaL_Buffer b;
    luaL_buffinit(L, &b);

    char buf[4096];
    ssize_t n;
    while ((n = read(out_pipe[0], buf, sizeof(buf))) > 0) {
        luaL_addlstring(&b, buf, (size_t)n);
    }
    close(out_pipe[0]);

    int status = 0;
    waitpid(pid, &status, 0);
    int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;

    luaL_pushresult(&b);
    lua_pushinteger(L, exit_code);
    return 2;
}
/* Buffer management and state API. */
/* nano.new_buffer() -> öppnar en ny tom buffert (kräver ENABLE_MULTIBUFFER) */
static int l_new_buffer(lua_State *L) {
#ifdef ENABLE_MULTIBUFFER
    open_buffer("", TRUE);
    titlebar(NULL);
    refresh_needed = TRUE;
#endif
    return 0;
}

/* nano.set_modified(bool) -> styr om bufferten räknas som ändrad */
static int l_set_modified(lua_State *L) {
    if (openfile) {
        openfile->modified = (lua_toboolean(L, 1) != 0);
        titlebar(NULL);
    }
    return 0;
}

/* nano.bindings() -> returnerar en tabell med alla aktiva Lua-genvägar */
static int l_get_bindings(lua_State *L) {
    lua_newtable(L);
    int i = 1;
    for (lua_keybind *kb = lua_bindings; kb != NULL; kb = kb->next) {
        lua_pushstring(L, kb->keystr);
        lua_rawseti(L, -2, i++);
    }
    return 1;
}

/* nano.flags() -> returnerar en Lua-tabell med nanos interna C-flaggor & mått */
static int l_get_flags(lua_State *L) {
    lua_newtable(L);

    /* Interna mått och siffror */
    lua_pushinteger(L, tabsize);
    lua_setfield(L, -2, "tabsize");
    lua_pushinteger(L, editwinrows);
    lua_setfield(L, -2, "rows");
    lua_pushinteger(L, editwincols);
    lua_setfield(L, -2, "cols");
    lua_pushinteger(L, margin);
    lua_setfield(L, -2, "margin");

    /* Booleska editor-flaggor (ISSET) */
    lua_pushboolean(L, ISSET(LINE_NUMBERS));
    lua_setfield(L, -2, "linenumbers");
    lua_pushboolean(L, ISSET(AUTOINDENT));
    lua_setfield(L, -2, "autoindent");
    lua_pushboolean(L, ISSET(TABS_TO_SPACES));
    lua_setfield(L, -2, "tabstospaces");
    lua_pushboolean(L, ISSET(SOFTWRAP));
    lua_setfield(L, -2, "softwrap");
    lua_pushboolean(L, ISSET(BREAK_LONG_LINES));
    lua_setfield(L, -2, "breaklonglines");
    lua_pushboolean(L, ISSET(SMART_HOME));
    lua_setfield(L, -2, "smarthome");
    lua_pushboolean(L, ISSET(USE_MOUSE));
    lua_setfield(L, -2, "mouse");
    lua_pushboolean(L, ISSET(NO_SYNTAX));
    lua_setfield(L, -2, "nosyntax");
    lua_pushboolean(L, ISSET(WHITESPACE_DISPLAY));
    lua_setfield(L, -2, "whitespace");
    lua_pushboolean(L, ISSET(CONSTANT_SHOW));
    lua_setfield(L, -2, "constantshow");
    lua_pushboolean(L, ISSET(VIEW_MODE));
    lua_setfield(L, -2, "viewmode");
    lua_pushboolean(L, ISSET(MAKE_BACKUP));
    lua_setfield(L, -2, "backup");
    lua_pushboolean(L, ISSET(MODERN_BINDINGS));
    lua_setfield(L, -2, "modernbindings");

    return 1;
}
/* Key binding cleanup and event hooks. */
static void clear_lua_bindings(lua_State *state) {
    while (lua_bindings != NULL) {
        lua_keybind *binding = lua_bindings;
        lua_bindings = binding->next;

        if (binding->shortcut) {
            /* The shortcut list outlives Lua, so clear its reference before freeing the key. */
            binding->shortcut->menus &= ~MMAIN;
            binding->shortcut->keystr = NULL;
        }
        if (state) {
            luaL_unref(state, LUA_REGISTRYINDEX, binding->func_ref);
        }
        free(binding->keystr);
        free(binding);
    }
}

static int l_on_event(lua_State *L) {
    const char *event = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);

    lua_pushvalue(L, 2);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);

    lua_hook *hk = nmalloc(sizeof(lua_hook));
    hk->event = copy_of(event);
    hk->func_ref = ref;
    hk->next = lua_hooks;
    lua_hooks = hk;
    return 0;
}

static void clear_lua_hooks(lua_State *state) {
    while (lua_hooks != NULL) {
        lua_hook *next = lua_hooks->next;
        if (state) {
            luaL_unref(state, LUA_REGISTRYINDEX, lua_hooks->func_ref);
        }
        free(lua_hooks->event);
        free(lua_hooks);
        lua_hooks = next;
    }
}

bool lua_trigger_event(const char *event) {
    if (!lua_state || !event) {
        return true;
    }

    bool allow = true;
    for (lua_hook *hk = lua_hooks; hk != NULL; hk = hk->next) {
        if (strcasecmp(hk->event, event) == 0) {
            lua_rawgeti(lua_state, LUA_REGISTRYINDEX, hk->func_ref);
            if (lua_pcall(lua_state, 0, 1, 0) != LUA_OK) {
                statusline(ALERT, "Lua hook-fel (%s): %s", event, lua_tostring(lua_state, -1));
                lua_pop(lua_state, 1);
            } else {
                if (lua_isboolean(lua_state, -1) && !lua_toboolean(lua_state, -1)) {
                    allow = false;
                }
                lua_pop(lua_state, 1);
            }
        }
    }
    return allow;
}

/* nano.reload() -> laddar om ~/.nanorc.lua i realtid */
static int l_reload(lua_State *L) {
    const char *home = getenv("HOME");
    if (!home) {
        return 0;
    }

    /* 1. Rensa gamla bindningar så de inte staplas på hög */
    clear_lua_bindings(L);
    clear_lua_hooks(L);

    /* 2. Nollställ eventuell custom titel-funktion ifall användaren tog bort den */
    lua_getglobal(L, "nano");
    if (lua_istable(L, -1)) {
        lua_pushnil(L);
        lua_setfield(L, -2, "title");
    }
    lua_pop(L, 1);

    /* 3. Kör om ~/.nanorc.lua */
    char path[512];
    const char suffix[] = "/.nanorc.lua";
    size_t home_len = strlen(home);
    if (home_len > sizeof(path) - sizeof(suffix)) {
        statusline(ALERT, "Lua reload-fel: sökvägen är för lång");
        return 0;
    }
    memcpy(path, home, home_len);
    memcpy(path + home_len, suffix, sizeof(suffix));
    if (luaL_dofile(L, path) != LUA_OK) {
        const char *err = lua_tostring(L, -1);
        statusline(ALERT, "Lua reload-fel: %s", err ? err : "okänt fel");
        lua_pop(L, 1);
        return 0;
    }

    /* 4. Rita om titelrad och redigeringsfönster direkt */
    refresh_needed = TRUE;
    if (topwin) {
        titlebar(NULL);
    }

    statusline(HUSH, "Laddade om ~/.nanorc.lua!");
    return 0;
}
/* Selection, spotlight, and prompt APIs. */
/* nano.spotlight(lineno, from_col, to_col) -> hoppar till raden och lyser upp ett spann */
static int l_spotlight(lua_State *L) {
    if (!openfile) {
        return 0;
    }

    ssize_t target_line = (ssize_t)luaL_checkinteger(L, 1);
    size_t from_col = (size_t)luaL_optinteger(L, 2, 1);
    size_t to_col = (size_t)luaL_optinteger(L, 3, 0);

    if (target_line < 1) {
        target_line = 1;
    }
    if (from_col < 1) {
        from_col = 1;
    }

    /* Hoppa till raden och startkolumnen */
    goto_line_and_column(target_line, from_col, TRUE);

    /* Om slutkolumn inte anges (eller är 0), markera resten av raden */
    size_t line_len = strlen(openfile->current->data);
    size_t start_x = (from_col - 1 <= line_len) ? (from_col - 1) : line_len;
    size_t end_x = (to_col == 0 || to_col > line_len) ? line_len : to_col;

    if (end_x <= start_x && line_len > 0) {
        start_x = 0;
        end_x = line_len;
    }

    spotlighted = TRUE;
    light_from_col = start_x;
    light_to_col = end_x;
    refresh_needed = TRUE;
    return 0;
}

/* nano.clear_spotlight() -> släcker markeringen */
static int l_clear_spotlight(lua_State *L) {
    spotlighted = FALSE;
    refresh_needed = TRUE;
    return 0;
}
/* nano.selection() -> returnerar markerad text som sträng, eller "" */
static int l_get_selection(lua_State *L) {
#ifndef NANO_TINY
    if (!openfile || !openfile->mark) {
        lua_pushstring(L, "");
        return 1;
    }

    linestruct *top;
    linestruct *bot;
    size_t top_x;
    size_t bot_x;
    get_region(&top, &top_x, &bot, &bot_x);

    luaL_Buffer b;
    luaL_buffinit(L, &b);

    if (top == bot) {
        if (bot_x > top_x) {
            luaL_addlstring(&b, top->data + top_x, bot_x - top_x);
        }
    } else {
        luaL_addstring(&b, top->data + top_x);
        luaL_addchar(&b, '\n');
        for (linestruct *line = top->next; line && line != bot; line = line->next) {
            luaL_addstring(&b, line->data);
            luaL_addchar(&b, '\n');
        }
        luaL_addlstring(&b, bot->data, bot_x);
    }

    luaL_pushresult(&b);
    return 1;
#else
    lua_pushstring(L, "");
    return 1;
#endif
}

/* nano.prompt(fråga [, förvalt_svar]) -> svar eller nil vid Ctrl+C */
static int l_prompt(lua_State *L) {
    const char *msg = luaL_checkstring(L, 1);
    const char *def = luaL_optstring(L, 2, "");

    int response = do_prompt(MEXECUTE, def, NULL, do_nothing, "%s", msg);

    if (response < 0) {
        lua_pushnil(L);
    } else {
        lua_pushstring(L, answer ? answer : "");
    }

    refresh_needed = TRUE;
    return 1;
}
/* Terminal drawing and popup APIs. */
/* Hjälpfunktion: parsa #RRGGBB till uint32_t för termbox2 */
static uint32_t hex_to_tb_color(const char *hex, uint32_t fallback) {
    if (!hex || hex[0] != '#' || strlen(hex) != 7) {
        return fallback;
    }
    char *end = NULL;
    unsigned long val = strtoul(hex + 1, &end, 16);
    return (end && *end == '\0') ? (uint32_t)val : fallback;
}

/* Hjälpfunktion: rita en UTF-8-sträng i termbox2 med maxbredd */
static void tb_draw_utf8(int x, int y, int max_w, const char *str, uintattr_t fg, uintattr_t bg) {
    if (!str || max_w <= 0) {
        return;
    }
    int col = 0;
    size_t off = 0;
    while (str[off] != '\0' && col < max_w) {
        uint32_t uc = 0;
        int len = tb_utf8_char_to_unicode(&uc, str + off);
        if (len <= 0) {
            uc = '?';
            len = 1;
        }
        int w = tb_wcwidth(uc);
        if (w < 1) {
            w = 1;
        }
        if (col + w > max_w) {
            break;
        }
        tb_set_cell(x + col, y, uc, fg, bg);
        col += w;
        off += (size_t)len;
    }
}
/* nano.screen_size() -> width, height */

static int l_screen_size(lua_State *L) {
    lua_pushinteger(L, tb_width());
    lua_pushinteger(L, tb_height());
    return 2;
}

/* nano.draw_text(x, y, text, fg_hex [, bg_hex [, bold]])
 * x och y är 0-baserade terminal-koordinater */
static int l_draw_text(lua_State *L) {
    int x = (int)luaL_checkinteger(L, 1);
    int y = (int)luaL_checkinteger(L, 2);
    const char *str = luaL_optstring(L, 3, "");
    uint32_t fg = hex_to_tb_color(luaL_optstring(L, 4, "#cdd6f4"), 0xCDD6F4);
    uint32_t bg = hex_to_tb_color(luaL_optstring(L, 5, ""), TB_DEFAULT);
    bool bold = lua_toboolean(L, 6) != 0;

    if (x < 0 || y < 0 || x >= tb_width() || y >= tb_height()) {
        return 0;
    }

    uintattr_t attr_fg = fg | (bold ? TB_BOLD : 0);
    tb_draw_utf8(x, y, tb_width() - x, str, attr_fg, bg);
    return 0;
}

/* nano.draw_box(x, y, w, h, fg_hex, bg_hex [, border]) */
static int l_draw_box(lua_State *L) {
    int x = (int)luaL_checkinteger(L, 1);
    int y = (int)luaL_checkinteger(L, 2);
    int w = (int)luaL_checkinteger(L, 3);
    int h = (int)luaL_checkinteger(L, 4);
    uint32_t fg = hex_to_tb_color(luaL_optstring(L, 5, "#cba6f7"), 0xCBA6F7);
    uint32_t bg = hex_to_tb_color(luaL_optstring(L, 6, "#1e1e2e"), 0x1E1E2E);
    bool border = lua_toboolean(L, 7) != 0;

    int sw = tb_width();
    int sh = tb_height();
    if (w <= 0 || h <= 0 || x >= sw || y >= sh) {
        return 0;
    }

    for (int r = 0; r < h; r++) {
        if (y + r < 0 || y + r >= sh) {
            continue;
        }
        for (int c = 0; c < w; c++) {
            if (x + c < 0 || x + c >= sw) {
                continue;
            }
            tb_set_cell(x + c, y + r, ' ', fg, bg);
        }
    }

    if (border && w >= 2 && h >= 2) {
        tb_set_cell(x, y, 0x256D, fg, bg);                 /* ╭ */
        tb_set_cell(x + w - 1, y, 0x256E, fg, bg);         /* ╮ */
        tb_set_cell(x, y + h - 1, 0x2570, fg, bg);         /* ╰ */
        tb_set_cell(x + w - 1, y + h - 1, 0x256F, fg, bg); /* ╯ */

        for (int c = 1; c < w - 1; c++) {
            tb_set_cell(x + c, y, 0x2500, fg, bg);         /* ─ */
            tb_set_cell(x + c, y + h - 1, 0x2500, fg, bg); /* ─ */
        }
        for (int r = 1; r < h - 1; r++) {
            tb_set_cell(x, y + r, 0x2502, fg, bg);         /* │ */
            tb_set_cell(x + w - 1, y + r, 0x2502, fg, bg); /* │ */
        }
    }
    return 0;
}

/* nano.popup(items [, opts]) -> selected_index (1-baserad), selected_text | nil
 * items: { "Val 1", "Val 2", ... }
 * opts:  { title = "Kommandopalett", bg = "#1e1e2e", fg = "#cdd6f4", border = "#cba6f7", sel_bg =
 * "#45475a", sel_fg = "#f5c2e7" }
 */
static int l_popup(lua_State *L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    int total_items = (int)lua_rawlen(L, 1);
    if (total_items == 0) {
        lua_pushnil(L);
        return 1;
    }

    /* Standardfärger (Catppuccin Mocha-stil) som kan skrivas över via opts */
    const char *title = " Välj ";
    uint32_t bg = 0x1E1E2E;
    uint32_t fg = 0xCDD6F4;
    uint32_t border = 0xCBA6F7;
    uint32_t sel_bg = 0x45475A;
    uint32_t sel_fg = 0xF5C2E7;
    int on_select_ref = LUA_NOREF;

    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "title");
        if (lua_isstring(L, -1)) {
            title = lua_tostring(L, -1);
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "bg");
        if (lua_isstring(L, -1)) {
            bg = hex_to_tb_color(lua_tostring(L, -1), bg);
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "fg");
        if (lua_isstring(L, -1)) {
            fg = hex_to_tb_color(lua_tostring(L, -1), fg);
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "border");
        if (lua_isstring(L, -1)) {
            border = hex_to_tb_color(lua_tostring(L, -1), border);
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "sel_bg");
        if (lua_isstring(L, -1)) {
            sel_bg = hex_to_tb_color(lua_tostring(L, -1), sel_bg);
        }
        lua_pop(L, 1);

        lua_getfield(L, 2, "sel_fg");
        if (lua_isstring(L, -1)) {
            sel_fg = hex_to_tb_color(lua_tostring(L, -1), sel_fg);
        }
        lua_pop(L, 1);
        lua_getfield(L, 2, "on_select");
        if (lua_isfunction(L, -1)) {
            on_select_ref = luaL_ref(L, LUA_REGISTRYINDEX);
        } else {
            lua_pop(L, 1);
        }
    }

    /* Läs in alla strängar från Lua-tabellen */
    const char **items = nmalloc(sizeof(char *) * (size_t)total_items);
    int *filtered = nmalloc(sizeof(int) * (size_t)total_items);
    for (int i = 0; i < total_items; i++) {
        lua_rawgeti(L, 1, i + 1);
        items[i] = luaL_optstring(L, -1, "");
        lua_pop(L, 1);
    }

    char query[128] = {0};
    size_t qlen = 0;
    int last_previewed = -1;
    int selected = 0;
    int scroll_offset = 0;
    int chosen_orig_idx = -1;
    tb_hide_cursor();

    while (true) {
        /* Filtrera listan baserat på söksträngen (skiftlägesokänsligt) */
        int fcount = 0;
        for (int i = 0; i < total_items; i++) {
            if (qlen == 0 || strcasestr(items[i], query) != NULL) {
                filtered[fcount++] = i;
            }
        }
        if (selected >= fcount) {
            selected = (fcount > 0) ? (fcount - 1) : 0;
        }
        if (selected < scroll_offset) {
            scroll_offset = selected;
        }

        /* Beräkna storlek och centrering på skärmen */
        int sw = tb_width();
        int sh = tb_height();
        int box_w = (sw * 65) / 100;
        if (box_w < 36) {
            box_w = sw - 4;
        }
        if (box_w > 90) {
            box_w = 90;
        }
        if (box_w < 10) {
            box_w = sw;
        }

        int max_visible = sh - 8;
        if (max_visible < 3) {
            max_visible = 3;
        }
        if (max_visible > 18) {
            max_visible = 18;
        }
        int list_rows = max_visible;
        if (fcount < max_visible) {
            list_rows = (fcount > 0) ? fcount : 1;
        }
        int box_h = list_rows + 4; /* Ram topp/botten + sökfält + separator */
        if (box_h > sh - 2) {
            box_h = sh - 2;
        }

        int x0 = (sw - box_w) / 2;
        int y0 = (sh - box_h) / 2;

        if (selected >= scroll_offset + list_rows) {
            scroll_offset = selected - list_rows + 1;
        }

        int current_orig = (fcount > 0) ? filtered[selected] : -1;
        if (on_select_ref != LUA_NOREF && current_orig >= 0 && current_orig != last_previewed) {
            last_previewed = current_orig;
            lua_rawgeti(L, LUA_REGISTRYINDEX, on_select_ref);
            lua_pushinteger(L, current_orig + 1);
            lua_rawgeti(L, 1, current_orig + 1);
            if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
                lua_pop(L, 1);
            }
        }
        /* Rita om bakgrundseditorn först så gammal text rensas under rutan */
        edit_refresh();

        /* Fyll rutans bakgrund och rita rundade Unicode-ramar */
        for (int r = 0; r < box_h; r++) {
            for (int c = 0; c < box_w; c++) {
                tb_set_cell(x0 + c, y0 + r, ' ', fg, bg);
            }
        }
        tb_set_cell(x0, y0, 0x256D, border, bg);                         /* ╭ */
        tb_set_cell(x0 + box_w - 1, y0, 0x256E, border, bg);             /* ╮ */
        tb_set_cell(x0, y0 + box_h - 1, 0x2570, border, bg);             /* ╰ */
        tb_set_cell(x0 + box_w - 1, y0 + box_h - 1, 0x256F, border, bg); /* ╯ */

        for (int c = 1; c < box_w - 1; c++) {
            tb_set_cell(x0 + c, y0, 0x2500, border, bg);             /* ─ */
            tb_set_cell(x0 + c, y0 + 2, 0x2500, border, bg);         /* ─ (under sökfält) */
            tb_set_cell(x0 + c, y0 + box_h - 1, 0x2500, border, bg); /* ─ */
        }
        for (int r = 1; r < box_h - 1; r++) {
            tb_set_cell(x0, y0 + r, 0x2502, border, bg);             /* │ */
            tb_set_cell(x0 + box_w - 1, y0 + r, 0x2502, border, bg); /* │ */
        }
        tb_set_cell(x0, y0 + 2, 0x251C, border, bg);             /* ├ */
        tb_set_cell(x0 + box_w - 1, y0 + 2, 0x2524, border, bg); /* ┤ */

        /* Rita titel och sökfält */
        tb_draw_utf8(x0 + 2, y0, box_w - 4, title, border | TB_BOLD, bg);
        char prompt_line[160];
        size_t query_len = 0;
        while (query_len < sizeof(prompt_line) - 4 && query[query_len] != '\0') {
            query_len++;
        }
        prompt_line[0] = '>';
        prompt_line[1] = ' ';
        for (size_t i = 0; i < query_len; i++) {
            prompt_line[i + 2] = query[i];
        }
        prompt_line[query_len + 2] = '_';
        prompt_line[query_len + 3] = '\0';
        tb_draw_utf8(x0 + 2, y0 + 1, box_w - 4, prompt_line, fg | TB_BOLD, bg);

        /* Rita filtrerade alternativ */
        if (fcount == 0) {
            tb_draw_utf8(x0 + 2, y0 + 3, box_w - 4, "(Inga träffar)", fg, bg);
        } else {
            for (int r = 0; r < list_rows && (scroll_offset + r) < fcount; r++) {
                int idx = scroll_offset + r;
                bool is_sel = (idx == selected);
                uintattr_t row_fg = is_sel ? (sel_fg | TB_BOLD) : fg;
                uintattr_t row_bg = is_sel ? sel_bg : bg;

                for (int c = 1; c < box_w - 1; c++) {
                    tb_set_cell(x0 + c, y0 + 3 + r, ' ', row_fg, row_bg);
                }

                tb_draw_utf8(x0 + 2, y0 + 3 + r, box_w - 4, items[filtered[idx]], row_fg, row_bg);
            }
        }

        tb_present();

        /* Vänta på tangenttryckning */
        struct tb_event ev;
        if (tb_poll_event(&ev) != TB_OK) {
            break;
        }
        if (ev.type != TB_EVENT_KEY) {
            continue;
        }

        if (ev.key == TB_KEY_ESC || ev.key == TB_KEY_CTRL_C) {
            break;
        }
        if (ev.key == TB_KEY_ENTER) {
            if (fcount > 0) {
                chosen_orig_idx = filtered[selected];
            }
            break;
        }
        if (ev.key == TB_KEY_ARROW_UP || ev.key == TB_KEY_CTRL_P) {
            if (selected > 0) {
                selected--;
            }
        } else if (ev.key == TB_KEY_ARROW_DOWN || ev.key == TB_KEY_CTRL_N) {
            if (selected + 1 < fcount) {
                selected++;
            }
        } else if (ev.key == TB_KEY_BACKSPACE || ev.key == TB_KEY_BACKSPACE2) {
            if (qlen > 0) {
                /* Stega bakåt över hel UTF-8-karaktär */
                while (qlen > 0 && (query[qlen - 1] & 0xC0) == 0x80) {
                    qlen--;
                }
                if (qlen > 0) {
                    qlen--;
                }
                query[qlen] = '\0';
                selected = 0;
                scroll_offset = 0;
            }
        } else if (ev.ch != 0 && !(ev.mod & (TB_MOD_CTRL | TB_MOD_ALT))) {
            char utf8[8];
            int len = tb_utf8_unicode_to_char(utf8, ev.ch);
            if (len > 0 && qlen + (size_t)len < sizeof(query) - 1) {
                memcpy(query + qlen, utf8, (size_t)len);
                qlen += (size_t)len;
                query[qlen] = '\0';
                selected = 0;
                scroll_offset = 0;
            }
        }
    }

    free(items);
    free(filtered);
    if (on_select_ref != LUA_NOREF) {
        luaL_unref(L, LUA_REGISTRYINDEX, on_select_ref);
    }
    /* Återställ editorn och markören */
    curs_set(1);
    refresh_needed = TRUE;

    if (chosen_orig_idx >= 0) {
        lua_pushinteger(L, chosen_orig_idx + 1);
        lua_rawgeti(L, 1, chosen_orig_idx + 1);
        return 2;
    }

    lua_pushnil(L);
    return 1;
}

/* nano.open(filepath [, new_buffer]) -> boolean
 * Öppnar en fil (eller byter till den om den redan är öppen i multibuffer-läge) */
/* File, buffer-list, and keyboard input APIs. */
static int l_open_file(lua_State *L) {
    const char *raw_path = luaL_checkstring(L, 1);
    bool new_buf = lua_isnone(L, 2) ? true : lua_toboolean(L, 2);

#ifndef ENABLE_MULTIBUFFER
    new_buf = false;
#endif

    char *expanded = expand_leading_tilde(raw_path);
    bool ok = open_buffer(expanded, new_buf);
    free(expanded);

    if (ok) {
#ifdef ENABLE_HISTORIES
        if (ISSET(POSITIONLOG) && openfile->filename[0]) {
            restore_cursor_position_if_any();
        }
#endif
        titlebar(NULL);
        refresh_needed = TRUE;
        prepare_for_display();
    }

    lua_pushboolean(L, (int)ok);
    return 1;
}

/* nano.buffers() -> returnerar en lista med alla öppna buffertars filnamn */
static int l_get_buffers(lua_State *L) {
    lua_newtable(L);
    if (!openfile) {
        return 1;
    }

#ifdef ENABLE_MULTIBUFFER
    openfilestruct *start = openfile;
    openfilestruct *curr = openfile;
    int idx = 1;
    do {
        const char *name =
            (curr->filename && curr->filename[0] != '\0') ? curr->filename : "New Buffer";
        lua_pushstring(L, name);
        lua_rawseti(L, -2, idx++);
        curr = curr->next;
    } while (curr && curr != start);
#else
    const char *name =
        (openfile->filename && openfile->filename[0] != '\0') ? openfile->filename : "New Buffer";
    lua_pushstring(L, name);
    lua_rawseti(L, -2, 1);
#endif
    return 1;
}
/* nano.read_key() -> key_name, char_or_nil, mouse_x, mouse_y */
static int l_read_key(lua_State *L) {

    edit_refresh();
    doupdate();
    struct tb_event ev;
    if (tb_poll_event(&ev) != TB_OK) {
        lua_pushstring(L, "ERR");
        return 1;
    }

    if (ev.type == TB_EVENT_RESIZE) {
        LINES = ev.h;
        COLS = ev.w;
        regenerate_screen();
        lua_pushstring(L, "RESIZE");
        return 1;
    }

    if (ev.type == TB_EVENT_MOUSE) {
        if (ev.key == TB_KEY_MOUSE_LEFT) {
            lua_pushstring(L, "MOUSE_LEFT");
        } else if (ev.key == TB_KEY_MOUSE_WHEEL_UP) {
            lua_pushstring(L, "WHEEL_UP");
        } else if (ev.key == TB_KEY_MOUSE_WHEEL_DOWN) {
            lua_pushstring(L, "WHEEL_DOWN");
        } else {
            lua_pushstring(L, "MOUSE_OTHER");
        }
        lua_pushnil(L);
        lua_pushinteger(L, ev.x);
        lua_pushinteger(L, ev.y);
        return 4;
    }

    if (ev.type == TB_EVENT_KEY) {
        if (ev.ch != 0) {
            char utf8[8];
            int len = tb_utf8_unicode_to_char(utf8, ev.ch);
            utf8[len > 0 ? len : 0] = '\0';
            lua_pushstring(L, "CHAR");
            lua_pushstring(L, utf8);
            return 2;
        }
        switch (ev.key) {
        case TB_KEY_ARROW_UP:
            lua_pushstring(L, "UP");
            break;
        case TB_KEY_ARROW_DOWN:
            lua_pushstring(L, "DOWN");
            break;
        case TB_KEY_ARROW_LEFT:
            lua_pushstring(L, "LEFT");
            break;
        case TB_KEY_ARROW_RIGHT:
            lua_pushstring(L, "RIGHT");
            break;
        case TB_KEY_ENTER:
            lua_pushstring(L, "ENTER");
            break;
        case TB_KEY_ESC:
            lua_pushstring(L, "ESC");
            break;
        case TB_KEY_BACKSPACE:
        case TB_KEY_BACKSPACE2:
            lua_pushstring(L, "BACKSPACE");
            break;
        default:
            lua_pushstring(L, "OTHER");
            break;
        }
        return 1;
    }

    lua_pushstring(L, "NONE");
    return 1;
}

static int l_redraw(lua_State *L) {
    (void)L;
    edit_refresh();
    doupdate();
    return 0;
}

/* Public Lua API registration. */
static const luaL_Reg nano_api[] = {
    /* Buffer inspection and editing. */
    {"filename", l_get_filename},
    {"lineno", l_get_lineno},
    {"col", l_get_col},
    {"modified", l_get_modified},
    {"line", l_get_line},
    {"set_line", l_set_line},
    {"insert", l_insert_text},
    {"lines", l_get_lines},
    {"text", l_get_text},
    {"goto_line", l_goto_line},
    {"set_lines", l_set_lines},
    {"selection", l_get_selection},
    {"set_modified", l_set_modified},

    /* Key bindings, events, and editor state. */
    {"bind", l_bind_key},
    {"bindings", l_get_bindings},
    {"on", l_on_event},
    {"reload", l_reload},
    {"flags", l_get_flags},

    /* Buffer and command helpers. */
    {"open", l_open_file},
    {"buffers", l_get_buffers},
    {"new_buffer", l_new_buffer},
    {"exec", l_exec},
    {"prompt", l_prompt},
    {"status", l_set_status},

    /* Colors, highlighting, and terminal UI. */
    {"set_color", l_set_color},
    {"spotlight", l_spotlight},
    {"clear_spotlight", l_clear_spotlight},
    {"screen_size", l_screen_size},
    {"draw_text", l_draw_text},
    {"draw_box", l_draw_box},
    {"popup", l_popup},
    {"read_key", l_read_key},
    {"redraw", l_redraw},
    {NULL, NULL},
};

void init_lua(void) {
    lua_state = luaL_newstate();
    if (!lua_state) {
        fprintf(stderr, "Lua error: could not create Lua state\n");
        return;
    }

    luaL_openlibs(lua_state);
    lua_newtable(lua_state);
    luaL_setfuncs(lua_state, nano_api, 0);
    lua_setglobal(lua_state, "nano");

    const char *home = getenv("HOME");
    if (home) {
        char path[512];
        const char suffix[] = "/.nanorc.lua";
        size_t home_len = strlen(home);
        if (home_len <= sizeof(path) - sizeof(suffix)) {
            memcpy(path, home, home_len);
            memcpy(path + home_len, suffix, sizeof(suffix));
            if (luaL_dofile(lua_state, path) != LUA_OK) {
                const char *err = lua_tostring(lua_state, -1);
                if (err && strstr(err, "No such file") == NULL) {
                    fprintf(stderr, "Lua error: %s\n", err);
                }
                lua_pop(lua_state, 1);
            }
        }
    }
}

void close_lua(void) {
    clear_lua_bindings(lua_state);
    clear_lua_hooks(lua_state);

    if (lua_state) {
        lua_close(lua_state);
        lua_state = NULL;
    }
}

const char *lua_get_custom_title(void) {
    static char title_buf[512];
    if (!lua_state) {
        return NULL;
    }

    lua_getglobal(lua_state, "nano");
    if (!lua_istable(lua_state, -1)) {
        lua_pop(lua_state, 1);
        return NULL;
    }

    lua_getfield(lua_state, -1, "title");
    if (!lua_isfunction(lua_state, -1)) {
        lua_pop(lua_state, 2);
        return NULL;
    }

    if (lua_pcall(lua_state, 0, 1, 0) != LUA_OK) {
        lua_pop(lua_state, 2);
        return NULL;
    }

    const char *res = NULL;
    if (lua_isstring(lua_state, -1)) {
        const char *title = lua_tostring(lua_state, -1);
        size_t title_len = strlen(title);
        if (title_len >= sizeof(title_buf)) {
            title_len = sizeof(title_buf) - 1;
        }
        for (size_t i = 0; i < title_len; ++i) {
            title_buf[i] = title[i];
        }
        title_buf[title_len] = '\0';
        res = title_buf;
    }

    lua_pop(lua_state, 2);
    return res;
}
#endif
