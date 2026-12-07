#include "prototypes.h"

#ifdef ENABLE_LUA
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static lua_State *L = NULL;

/* Enkel lista för tangentbindningar i Lua */
typedef struct lua_keybind {
	char *keystr;
	int func_ref;
	struct lua_keybind *next;
} lua_keybind;

static lua_keybind *lua_bindings = NULL;

/* nano.filename() -> string */
static int l_get_filename(lua_State *L)
{
	if (openfile && openfile->filename && openfile->filename[0] != '\0')
		lua_pushstring(L, openfile->filename);
	else
		lua_pushstring(L, "New Buffer");
	return 1;
}

/* nano.lineno() -> integer */
static int l_get_lineno(lua_State *L)
{
	lua_pushinteger(L, (openfile && openfile->current) ? openfile->current->lineno : 1);
	return 1;
}

/* nano.col() -> integer (1-baserad kolumn) */
static int l_get_col(lua_State *L)
{
	lua_pushinteger(L, openfile ? (openfile->current_x + 1) : 1);
	return 1;
}

/* nano.modified() -> boolean */
static int l_get_modified(lua_State *L)
{
	lua_pushboolean(L, openfile ? openfile->modified : 0);
	return 1;
}

/* nano.status(msg) -> skriver i statusraden */
static int l_set_status(lua_State *L)
{
	const char *msg = luaL_checkstring(L, 1);
	statusline(HUSH, "%s", msg);
	return 0;
}

/* nano.line() -> hämtar texten på nuvarande rad */
static int l_get_line(lua_State *L)
{
	if (openfile && openfile->current && openfile->current->data)
		lua_pushstring(L, openfile->current->data);
	else
		lua_pushstring(L, "");
	return 1;
}

/* nano.set_line(str) -> ersätter texten på nuvarande rad (med Undo-stöd!) */
static int l_set_line(lua_State *L)
{
	const char *new_text = luaL_checkstring(L, 1);
	if (!openfile || !openfile->current)
		return 0;

	add_undo(REPLACE, NULL);

	size_t old_len = strlen(openfile->current->data);
	size_t new_len = strlen(new_text);

	free(openfile->current->data);
	openfile->current->data = copy_of(new_text);

	openfile->totsize = openfile->totsize - old_len + new_len;
	if (openfile->current_x > new_len)
		openfile->current_x = new_len;
	openfile->placewewant = xplustabs();

	update_undo(REPLACE);
	set_modified();
	refresh_needed = TRUE;
	return 0;
}

/* nano.insert(str) -> infogar text vid nuvarande markörposition */
static int l_insert_text(lua_State *L)
{
	const char *ins = luaL_checkstring(L, 1);
	if (!openfile || !openfile->current || !ins)
		return 0;

	size_t ins_len = strlen(ins);
	if (ins_len == 0)
		return 0;

	add_undo(REPLACE, NULL);

	char *old = openfile->current->data;
	size_t old_len = strlen(old);
	size_t pos = openfile->current_x;

	char *combined = nmalloc(old_len + ins_len + 1);
	memcpy(combined, old, pos);
	memcpy(combined + pos, ins, ins_len);
	memcpy(combined + pos + ins_len, old + pos, old_len - pos + 1);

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

/* nano.bind("M-L", function() ... end) */
static int l_bind_key(lua_State *L)
{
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
	return 0;
}

/* Kallas från C när en tangent trycks i huvudloopen */
bool lua_try_execute_key(const char *keystr)
{
	if (!L || !keystr)
		return false;

	for (lua_keybind *kb = lua_bindings; kb != NULL; kb = kb->next) {
		if (strcasecmp(kb->keystr, keystr) == 0) {
			lua_rawgeti(L, LUA_REGISTRYINDEX, kb->func_ref);
			if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
				statusline(ALERT, "Lua error: %s", lua_tostring(L, -1));
				lua_pop(L, 1);
			}
			return true;
		}
	}
	return false;
}

static int l_get_lines(lua_State *L)
{
	lua_newtable(L);
	if (!openfile || !openfile->filetop)
		return 1;

	int index = 1;
	for (linestruct *line = openfile->filetop; line != NULL; line = line->next) {
		lua_pushstring(L, line->data ? line->data : "");
		lua_rawseti(L, -2, index++);
	}
	return 1;
}

static int l_get_text(lua_State *L)
{
	if (!openfile || !openfile->filetop) {
		lua_pushstring(L, "");
		return 1;
	}

	luaL_Buffer b;
	luaL_buffinit(L, &b);

	for (linestruct *line = openfile->filetop; line != NULL; line = line->next) {
		if (line->data)
			luaL_addstring(&b, line->data);
		if (line->next != NULL)
			luaL_addchar(&b, '\n');
	}

	luaL_pushresult(&b);
	return 1;
}
/* nano.goto_line(lineno [, col]) -> hoppar till angiven rad och kolumn */
static int l_goto_line(lua_State *L)
{
	if (!openfile)
		return 0;

	ssize_t target_line = (ssize_t)luaL_checkinteger(L, 1);
	ssize_t target_col = (ssize_t)luaL_optinteger(L, 2, 1);

	if (target_line < 1)
		target_line = 1;
	if (target_col < 1)
		target_col = 1;

	goto_line_and_column(target_line, target_col, TRUE);
	refresh_needed = TRUE;
	return 0;
}

/* nano.set_lines(table) -> ersätter hela filens rader med en Lua-tabell */
static int l_set_lines(lua_State *L)
{
	luaL_checktype(L, 1, LUA_TTABLE);
	if (!openfile)
		return 0;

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

			if (prev)
				prev->next = node;
			else
				new_top = node;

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
	set_modified();
	refresh_needed = TRUE;
	return 0;
}

/* nano.set_color("titlebar", "black", "cyan") -> sätter UI-färger säkert via ncurses */
static int l_set_color(lua_State *L)
{
#ifdef ENABLE_COLOR
	const char *elem_name = luaL_checkstring(L, 1);
	const char *fg_str    = luaL_checkstring(L, 2);
	const char *bg_str    = luaL_optstring(L, 3, "normal");

	if (!has_colors())
		return 0;

	if (strcasecmp(fg_str, "default") == 0 || fg_str[0] == '\0')
		fg_str = "normal";
	if (strcasecmp(bg_str, "default") == 0 || bg_str[0] == '\0')
		bg_str = "normal";

	int element = -1;
	if      (strcasecmp(elem_name, "titlebar") == 0)     element = TITLE_BAR;
	else if (strcasecmp(elem_name, "linenumber") == 0)   element = LINE_NUMBER;
	else if (strcasecmp(elem_name, "guidestripe") == 0)  element = GUIDE_STRIPE;
	else if (strcasecmp(elem_name, "scrollbar") == 0)    element = SCROLL_BAR;
	else if (strcasecmp(elem_name, "selected") == 0)     element = SELECTED_TEXT;
	else if (strcasecmp(elem_name, "spotlighted") == 0)  element = SPOTLIGHTED;
	else if (strcasecmp(elem_name, "miniinfobar") == 0)  element = MINI_INFOBAR;
	else if (strcasecmp(elem_name, "promptbar") == 0)    element = PROMPT_BAR;
	else if (strcasecmp(elem_name, "statusbar") == 0)    element = STATUS_BAR;
	else if (strcasecmp(elem_name, "errormessage") == 0) element = ERROR_MESSAGE;
	else if (strcasecmp(elem_name, "keycombo") == 0)     element = KEY_COMBO;
	else if (strcasecmp(elem_name, "functiontag") == 0)  element = FUNCTION_TAG;
	else
		return luaL_error(L, "Okänt UI-element: %s", elem_name);

	bool vivid = false, thick = false;
	short fg = color_to_short(fg_str, &vivid, &thick);
	if (fg == BAD_COLOR)
		return luaL_error(L, "Ogiltig förgrundsfärg: %s", fg_str);

	bool bg_vivid = false, bg_thick = false;
	short bg = color_to_short(bg_str, &bg_vivid, &bg_thick);
	if (bg == BAD_COLOR)
		return luaL_error(L, "Ogiltig bakgrundsfärg: %s", bg_str);

	/* Ge varje UI-element ett eget reserverat färgpar i ncurses (t.ex. 200 + element) */
	short pair_id = (short)(200 + element);
	if (pair_id < COLOR_PAIRS) {
		init_pair(pair_id, fg, bg);
		interface_color_pair[element] = COLOR_PAIR(pair_id) | (thick ? A_BOLD : A_NORMAL);
	}

	/* Rita om skärmen direkt om vi är igång */
	if (we_are_running) {
		refresh_needed = TRUE;
		if (topwin) titlebar(NULL);
		if (footwin) bottombars(currmenu);
	}
#endif
	return 0;
}



#include <sys/wait.h>
#include <unistd.h>

/* nano.exec(cmd [, stdin_str]) -> output_str, exit_code */
static int l_exec(lua_State *L)
{
	const char *cmd = luaL_checkstring(L, 1);
	size_t in_len = 0;
	const char *in_data = luaL_optlstring(L, 2, NULL, &in_len);

	int in_pipe[2], out_pipe[2];
	if (pipe(in_pipe) < 0 || pipe(out_pipe) < 0)
		return luaL_error(L, "Kunde inte skapa pipe");

	pid_t pid = fork();
	if (pid < 0) {
		close(in_pipe[0]); close(in_pipe[1]);
		close(out_pipe[0]); close(out_pipe[1]);
		return luaL_error(L, "fork() misslyckades");
	}

	if (pid == 0) {
		/* Barnprocess: koppla stdin och stdout/stderr till våra pipes */
		dup2(in_pipe[0], STDIN_FILENO);
		dup2(out_pipe[1], STDOUT_FILENO);
		dup2(out_pipe[1], STDERR_FILENO);

		close(in_pipe[0]); close(in_pipe[1]);
		close(out_pipe[0]); close(out_pipe[1]);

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
			if (n <= 0)
				break;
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
/* nano.new_buffer() -> öppnar en ny tom buffert (kräver ENABLE_MULTIBUFFER) */
static int l_new_buffer(lua_State *L)
{
#ifdef ENABLE_MULTIBUFFER
	open_buffer("", TRUE);
	titlebar(NULL);
	refresh_needed = TRUE;
#endif
	return 0;
}

/* nano.set_modified(bool) -> styr om bufferten räknas som ändrad */
static int l_set_modified(lua_State *L)
{
	if (openfile) {
		openfile->modified = lua_toboolean(L, 1);
		titlebar(NULL);
	}
	return 0;
}

/* nano.bindings() -> returnerar en tabell med alla aktiva Lua-genvägar */
static int l_get_bindings(lua_State *L)
{
	lua_newtable(L);
	int i = 1;
	for (lua_keybind *kb = lua_bindings; kb != NULL; kb = kb->next) {
		lua_pushstring(L, kb->keystr);
		lua_rawseti(L, -2, i++);
	}
	return 1;
}

/* nano.flags() -> returnerar en Lua-tabell med nanos interna C-flaggor & mått */
static int l_get_flags(lua_State *L)
{
	lua_newtable(L);

	/* Interna mått och siffror */
	lua_pushinteger(L, tabsize);      lua_setfield(L, -2, "tabsize");
	lua_pushinteger(L, editwinrows);  lua_setfield(L, -2, "rows");
	lua_pushinteger(L, editwincols);  lua_setfield(L, -2, "cols");
	lua_pushinteger(L, margin);       lua_setfield(L, -2, "margin");

	/* Booleska editor-flaggor (ISSET) */
	lua_pushboolean(L, ISSET(LINE_NUMBERS));       lua_setfield(L, -2, "linenumbers");
	lua_pushboolean(L, ISSET(AUTOINDENT));         lua_setfield(L, -2, "autoindent");
	lua_pushboolean(L, ISSET(TABS_TO_SPACES));     lua_setfield(L, -2, "tabstospaces");
	lua_pushboolean(L, ISSET(SOFTWRAP));           lua_setfield(L, -2, "softwrap");
	lua_pushboolean(L, ISSET(BREAK_LONG_LINES));   lua_setfield(L, -2, "breaklonglines");
	lua_pushboolean(L, ISSET(SMART_HOME));         lua_setfield(L, -2, "smarthome");
	lua_pushboolean(L, ISSET(USE_MOUSE));          lua_setfield(L, -2, "mouse");
	lua_pushboolean(L, ISSET(NO_SYNTAX));          lua_setfield(L, -2, "nosyntax");
	lua_pushboolean(L, ISSET(WHITESPACE_DISPLAY)); lua_setfield(L, -2, "whitespace");
	lua_pushboolean(L, ISSET(CONSTANT_SHOW));      lua_setfield(L, -2, "constantshow");
	lua_pushboolean(L, ISSET(VIEW_MODE));          lua_setfield(L, -2, "viewmode");
	lua_pushboolean(L, ISSET(MAKE_BACKUP));        lua_setfield(L, -2, "backup");
	lua_pushboolean(L, ISSET(MODERN_BINDINGS));    lua_setfield(L, -2, "modernbindings");

	return 1;
}
/* Hjälpfunktion: rensa alla gamla Lua-tangentbindningar före omladdning */
static void clear_lua_bindings(lua_State *L)
{
	while (lua_bindings != NULL) {
		lua_keybind *next = lua_bindings->next;
		luaL_unref(L, LUA_REGISTRYINDEX, lua_bindings->func_ref);
		free(lua_bindings->keystr);
		free(lua_bindings);
		lua_bindings = next;
	}
}

/* nano.reload() -> laddar om ~/.nanorc.lua i realtid */
static int l_reload(lua_State *L)
{
	const char *home = getenv("HOME");
	if (!home)
		return 0;

	/* 1. Rensa gamla bindningar så de inte staplas på hög */
	clear_lua_bindings(L);

	/* 2. Nollställ eventuell custom titel-funktion ifall användaren tog bort den */
	lua_getglobal(L, "nano");
	if (lua_istable(L, -1)) {
		lua_pushnil(L);
		lua_setfield(L, -2, "title");
	}
	lua_pop(L, 1);

	/* 3. Kör om ~/.nanorc.lua */
	char path[512];
	snprintf(path, sizeof(path), "%s/.nanorc.lua", home);
	if (luaL_dofile(L, path) != LUA_OK) {
		const char *err = lua_tostring(L, -1);
		statusline(ALERT, "Lua reload-fel: %s", err ? err : "okänt fel");
		lua_pop(L, 1);
		return 0;
	}

	/* 4. Rita om titelrad och redigeringsfönster direkt */
	refresh_needed = TRUE;
	if (topwin)
		titlebar(NULL);

	statusline(HUSH, "♻️  Laddade om ~/.nanorc.lua!");
	return 0;
}

void init_lua(void)
{
	L = luaL_newstate();
	luaL_openlibs(L);

	lua_newtable(L);
	lua_pushcfunction(L, l_reload);        lua_setfield(L, -2, "reload");
	lua_pushcfunction(L, l_get_flags);     lua_setfield(L, -2, "flags");
	lua_pushcfunction(L, l_new_buffer);    lua_setfield(L, -2, "new_buffer");
	lua_pushcfunction(L, l_set_modified);  lua_setfield(L, -2, "set_modified");
	lua_pushcfunction(L, l_get_bindings);  lua_setfield(L, -2, "bindings");
	lua_pushcfunction(L, l_exec);          lua_setfield(L, -2, "exec");
	lua_pushcfunction(L, l_set_color);     lua_setfield(L, -2, "set_color");
	lua_pushcfunction(L, l_goto_line);     lua_setfield(L, -2, "goto_line");
	lua_pushcfunction(L, l_set_lines);     lua_setfield(L, -2, "set_lines");
	lua_pushcfunction(L, l_get_filename);  lua_setfield(L, -2, "filename");
	lua_pushcfunction(L, l_get_lineno);    lua_setfield(L, -2, "lineno");
	lua_pushcfunction(L, l_get_col);       lua_setfield(L, -2, "col");
	lua_pushcfunction(L, l_get_modified);  lua_setfield(L, -2, "modified");
	lua_pushcfunction(L, l_set_status);    lua_setfield(L, -2, "status");
	lua_pushcfunction(L, l_get_line);      lua_setfield(L, -2, "line");
	lua_pushcfunction(L, l_set_line);      lua_setfield(L, -2, "set_line");
	lua_pushcfunction(L, l_insert_text);   lua_setfield(L, -2, "insert");
	lua_pushcfunction(L, l_bind_key);      lua_setfield(L, -2, "bind");
	lua_pushcfunction(L, l_get_lines);     lua_setfield(L, -2, "lines");
	lua_pushcfunction(L, l_get_text);      lua_setfield(L, -2, "text");

	lua_setglobal(L, "nano");

	const char *home = getenv("HOME");
	if (home) {
		char path[512];
		snprintf(path, sizeof(path), "%s/.nanorc.lua", home);
		if (luaL_dofile(L, path) != LUA_OK) {
			const char *err = lua_tostring(L, -1);
			if (err && strstr(err, "No such file") == NULL)
				fprintf(stderr, "Lua error: %s\n", err);
			lua_pop(L, 1);
		}
	}
}

void close_lua(void)
{
	while (lua_bindings) {
		lua_keybind *next = lua_bindings->next;
		free(lua_bindings->keystr);
		free(lua_bindings);
		lua_bindings = next;
	}
	if (L) {
		lua_close(L);
		L = NULL;
	}
}

const char *lua_get_custom_title(void)
{
	static char title_buf[512];
	if (!L)
		return NULL;

	lua_getglobal(L, "nano");
	if (!lua_istable(L, -1)) {
		lua_pop(L, 1);
		return NULL;
	}

	lua_getfield(L, -1, "title");
	if (!lua_isfunction(L, -1)) {
		lua_pop(L, 2);
		return NULL;
	}

	if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
		lua_pop(L, 2);
		return NULL;
	}

	const char *res = NULL;
	if (lua_isstring(L, -1)) {
		snprintf(title_buf, sizeof(title_buf), "%s", lua_tostring(L, -1));
		res = title_buf;
	}

	lua_pop(L, 2);
	return res;
}
#endif
