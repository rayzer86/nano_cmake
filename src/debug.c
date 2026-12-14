/**************************************************************************
 *   debug.c  --  Runtime debugging helpers for nano.                     *
 **************************************************************************/

#include "prototypes.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifdef ENABLE_MULTIBUFFER
void append_global_line(const char *format, ...)
{
	va_list args;
	char *text;
	linestruct *line;

	va_start(args, format);
	if (vasprintf(&text, format, args) < 0) {
		va_end(args);
		statusline(ALERT, _("Could not format global-variable value"));
		return;
	}
	va_end(args);

	if (openfile->filebot == openfile->filetop && openfile->filetop->data[0] == '\0') {
		free(openfile->filetop->data);
		openfile->filetop->data = text;
	} else {
		line = make_new_node(openfile->filebot);
		line->data = text;
		openfile->filebot->next = line;
		openfile->filebot = line;
		openfile->totsize++;
	}

	openfile->totsize += mbstrlen(text);
}

static void append_global_string(const char *name, const char *value)
{
	char *escaped;
	size_t length;
	size_t capacity = 1;
	size_t position = 0;

	if (value == NULL) {
		append_global_line("%s = NULL", name);
		return;
	}

	length = strlen(value);
	for (size_t i = 0; i < length; i++) {
		unsigned char character = (unsigned char)value[i];
		if (character == '\\' || character == '"' || character == '\n' ||
				character == '\r' || character == '\t') {
			capacity += 2;
		} else if (character < 0x20 || character == 0x7F) {
			capacity += 4;
		} else {
			capacity++;
		}
	}

	escaped = nmalloc(capacity);
	for (size_t i = 0; i < length; i++) {
		unsigned char character = (unsigned char)value[i];

		if (character == '\\' || character == '"') {
			escaped[position++] = '\\';
			escaped[position++] = (char)character;
		} else if (character == '\n' || character == '\r' || character == '\t') {
			char escaped_character = 't';

			if (character == '\n') {
				escaped_character = 'n';
			} else if (character == '\r') {
				escaped_character = 'r';
			}
			escaped[position++] = '\\';
			escaped[position++] = escaped_character;
		} else if (character < 0x20 || character == 0x7F) {
			static const char digits[] = "0123456789ABCDEF";
			escaped[position++] = '\\';
			escaped[position++] = 'x';
			escaped[position++] = digits[character >> 4];
			escaped[position++] = digits[character & 0x0F];
		} else {
			escaped[position++] = (char)character;
		}
	}
	escaped[position] = '\0';

	append_global_line("%s = \"%s\"", name, escaped);
	free(escaped);
}

static const char *function_name(void (*function)(void))
{
	for (funcstruct *item = allfuncs; item != NULL; item = item->next) {
		if (item->func == function) {
			return item->tag;
		}
	}

	return "(unassigned)";
}

static void append_shortcuts(void)
{
	static const struct {
		int menu;
		const char *name;
	} menus[] = {
		{MMAIN, "Main"}, {MWHEREIS, "Where Is"}, {MREPLACE, "Replace"},
		{MREPLACEWITH, "Replace With"}, {MGOTOLINE, "Go To Line"},
		{MWRITEFILE, "Write File"}, {MINSERTFILE, "Insert File"},
		{MEXECUTE, "Execute"}, {MHELP, "Help"}, {MSPELL, "Spell"},
		{MBROWSER, "Browser"}, {MWHEREISFILE, "Where Is File"},
		{MGOTODIR, "Go To Directory"}, {MYESNO, "Yes/No"},
		{MLINTER, "Linter"}, {MFINDINHELP, "Find in Help"},
	};

	append_global_line("");
	append_global_line("Keyboard shortcuts (key -> action; menus where available):");

	for (keystruct *shortcut = sclist; shortcut != NULL; shortcut = shortcut->next) {
		append_global_line("%s -> %s", shortcut->keystr ? shortcut->keystr : "(no key)",
						   function_name(shortcut->func));
		for (size_t i = 0; i < sizeof(menus) / sizeof(menus[0]); i++) {
			if (shortcut->menus & menus[i].menu) {
				append_global_line("  Menu: %s", menus[i].name);
			}
		}
#ifdef ENABLE_NANORC
		if (shortcut->expansion != NULL) {
			append_global_line("  Expands to: %s", shortcut->expansion);
		}
#endif
	}
}

#ifdef ENABLE_NANORC
static void append_rcfile_options(void)
{
	size_t count;
	const rcoption *options = get_rc_options(&count);

	append_global_line("");
	append_global_line("Effective .nanorc options:");

	for (size_t i = 0; i < count; i++) {
		const rcoption *option = &options[i];
		long flag = option->flag;

		if (flag > 0 && flag < _FENCE_) {
			append_global_line("%s = %s", option->name, ISSET(flag) ? "set" : "unset");
			continue;
		}

#ifdef ENABLE_COLOR
		if (flag >= _FENCE_) {
			int element = (int)(flag - _FENCE_);
			colortype *color = color_combo[element];

			if (color == NULL) {
				append_global_line("%s = (not configured)", option->name);
			} else {
				append_global_line("%s = foreground %d, background %d, attributes %d",
								   option->name, color->fg, color->bg, color->attributes);
			}
			continue;
		}
#endif

		if (strcmp(option->name, "backupdir") == 0) {
			append_global_string(option->name, backup_dir);
		}
#ifdef ENABLE_JUSTIFY
		else if (strcmp(option->name, "brackets") == 0) {
			append_global_string(option->name, brackets);
		}
		else if (strcmp(option->name, "punct") == 0) {
			append_global_string(option->name, punct);
		}
		else if (strcmp(option->name, "quotestr") == 0) {
			append_global_line("%s = (compiled regex; source is shown in parsed directives)",
							   option->name);
		}
#endif
#ifdef ENABLED_WRAPORJUSTIFY
		else if (strcmp(option->name, "fill") == 0) {
			append_global_line("%s = %zd", option->name, fill);
		}
#endif
#ifndef NANO_TINY
		else if (strcmp(option->name, "guidestripe") == 0) {
			append_global_line("%s = %zd", option->name, stripe_column);
		}
		else if (strcmp(option->name, "matchbrackets") == 0) {
			append_global_string(option->name, matchbrackets);
		}
		else if (strcmp(option->name, "tabsize") == 0) {
			append_global_line("%s = %zd", option->name, tabsize);
		}
		else if (strcmp(option->name, "whitespace") == 0) {
			append_global_string(option->name, whitespace);
		}
		else if (strcmp(option->name, "wordchars") == 0) {
			append_global_string(option->name, word_chars);
		}
#endif
#ifdef ENABLE_OPERATINGDIR
		else if (strcmp(option->name, "operatingdir") == 0) {
			append_global_string(option->name, operating_dir);
		}
#endif
#ifdef ENABLE_SPELLER
		else if (strcmp(option->name, "speller") == 0) {
			append_global_string(option->name, alt_speller);
		}
#endif
		else {
			append_global_line("%s = (value not exposed)", option->name);
		}
	}
}

static void append_rcfile_directives(void)
{
	append_global_line("");
	append_global_line("Parsed .nanorc directives (file:line: directive):");
	append_rcfile_directives_to_buffer();
}
#endif

#define GLOBAL_BOOL(variable) \
	append_global_line(#variable " = %s", (variable) ? "true" : "false")
#define GLOBAL_INT(variable) append_global_line(#variable " = %d", (int)(variable))
#define GLOBAL_SIZE(variable) append_global_line(#variable " = %zu", (size_t)(variable))
#define GLOBAL_SSIZE(variable) append_global_line(#variable " = %zd", (ssize_t)(variable))
#define GLOBAL_POINTER(variable) append_global_line(#variable " = %p", (void *)(variable))
#define GLOBAL_STRING(variable) append_global_string(#variable, (variable))

void show_global_variables(void)
{
	make_new_buffer();
	append_global_line("Runtime values of global.c variables");
	append_global_line("String pointers show contents; other pointers show addresses.");

#ifndef NANO_TINY
	GLOBAL_INT(the_window_resized);
	GLOBAL_INT(resized_for_browser);
#endif
	GLOBAL_BOOL(on_a_vt);
	GLOBAL_BOOL(using_utf8);
	GLOBAL_BOOL(shifted_metas);
	GLOBAL_BOOL(meta_key);
	GLOBAL_BOOL(shift_held);
	GLOBAL_BOOL(mute_modifiers);
	GLOBAL_BOOL(we_are_running);
	GLOBAL_BOOL(more_than_one);
	GLOBAL_BOOL(report_size);
	GLOBAL_BOOL(ran_a_tool);
#ifndef NANO_TINY
	GLOBAL_STRING(foretext);
#endif
	GLOBAL_INT(final_status);
	GLOBAL_BOOL(inhelp);
	GLOBAL_STRING(title);
	GLOBAL_BOOL(refresh_needed);
	GLOBAL_BOOL(united_sidescroll);
	GLOBAL_BOOL(focusing);
	GLOBAL_BOOL(as_an_at);
	GLOBAL_BOOL(control_C_was_pressed);
	GLOBAL_INT(lastmessage);
	GLOBAL_POINTER(pletion_line);
	GLOBAL_BOOL(also_the_last);
	GLOBAL_STRING(answer);
	GLOBAL_STRING(last_search);
	GLOBAL_INT(didfind);
	GLOBAL_STRING(present_path);

	for (size_t i = 0; i < sizeof(flags) / sizeof(flags[0]); i++) {
		append_global_line("flags[%zu] = %u", i, flags[i]);
	}

	GLOBAL_INT(controlleft);
	GLOBAL_INT(controlright);
	GLOBAL_INT(controlup);
	GLOBAL_INT(controldown);
	GLOBAL_INT(controlhome);
	GLOBAL_INT(controlend);
#ifndef NANO_TINY
	GLOBAL_INT(controldelete);
	GLOBAL_INT(controlshiftdelete);
	GLOBAL_INT(shiftup);
	GLOBAL_INT(shiftdown);
	GLOBAL_INT(shiftcontrolleft);
	GLOBAL_INT(shiftcontrolright);
	GLOBAL_INT(shiftcontrolup);
	GLOBAL_INT(shiftcontroldown);
	GLOBAL_INT(shiftcontrolhome);
	GLOBAL_INT(shiftcontrolend);
	GLOBAL_INT(altleft);
	GLOBAL_INT(altright);
	GLOBAL_INT(altup);
	GLOBAL_INT(altdown);
	GLOBAL_INT(althome);
	GLOBAL_INT(altend);
	GLOBAL_INT(altpageup);
	GLOBAL_INT(altpagedown);
	GLOBAL_INT(altinsert);
	GLOBAL_INT(altdelete);
	GLOBAL_INT(shiftaltleft);
	GLOBAL_INT(shiftaltright);
	GLOBAL_INT(shiftaltup);
	GLOBAL_INT(shiftaltdown);
#endif
	GLOBAL_INT(mousefocusin);
	GLOBAL_INT(mousefocusout);
	GLOBAL_INT(operatorslash);
	GLOBAL_INT(operatorstar);
	GLOBAL_INT(operatorminus);
	GLOBAL_INT(operatorplus);

#ifdef ENABLED_WRAPORJUSTIFY
	GLOBAL_SSIZE(fill);
	GLOBAL_SIZE(wrap_at);
#endif
	GLOBAL_POINTER(topwin);
	GLOBAL_POINTER(midwin);
	GLOBAL_POINTER(footwin);
	GLOBAL_INT(editwinrows);
	GLOBAL_INT(editwincols);
	GLOBAL_INT(margin);
	GLOBAL_INT(sidebar);
#ifndef NANO_TINY
	GLOBAL_POINTER(bardata);
	GLOBAL_SSIZE(stripe_column);
	GLOBAL_INT(cycling_aim);
#endif
	GLOBAL_POINTER(cutbuffer);
	GLOBAL_POINTER(cutbottom);
	GLOBAL_BOOL(keep_cutbuffer);
	GLOBAL_POINTER(openfile);
	GLOBAL_POINTER(startfile);

#ifndef NANO_TINY
	GLOBAL_STRING(matchbrackets);
	GLOBAL_STRING(whitespace);
	append_global_line("whitelen[0] = %d", whitelen[0]);
	append_global_line("whitelen[1] = %d", whitelen[1]);
#endif
#ifdef ENABLE_JUSTIFY
	GLOBAL_STRING(punct);
	GLOBAL_STRING(brackets);
	append_global_line("quotestr = (compiled regex; source string freed after compilation)");
	append_global_line("quotereg = %p", (void *)&quotereg);
#endif
	GLOBAL_STRING(word_chars);
	GLOBAL_SSIZE(tabsize);
#ifndef NANO_TINY
	GLOBAL_STRING(backup_dir);
#endif
#ifdef ENABLE_OPERATINGDIR
	GLOBAL_STRING(operating_dir);
#endif
#ifdef ENABLE_SPELLER
	GLOBAL_STRING(alt_speller);
#endif
#ifdef ENABLE_COLOR
	GLOBAL_POINTER(syntaxes);
	GLOBAL_STRING(syntaxstr);
	GLOBAL_BOOL(have_palette);
	GLOBAL_BOOL(rescind_colors);
	GLOBAL_BOOL(perturbed);
	GLOBAL_BOOL(recook);
#endif
	GLOBAL_INT(currmenu);
	GLOBAL_POINTER(sclist);
	GLOBAL_POINTER(tailsc);
	GLOBAL_POINTER(allfuncs);
	GLOBAL_POINTER(tailfunc);
	GLOBAL_POINTER(exitfunc);
	GLOBAL_POINTER(search_history);
	GLOBAL_POINTER(replace_history);
	GLOBAL_POINTER(execute_history);
#ifdef ENABLE_HISTORIES
	GLOBAL_POINTER(searchtop);
	GLOBAL_POINTER(searchbot);
	GLOBAL_POINTER(replacetop);
	GLOBAL_POINTER(replacebot);
	GLOBAL_POINTER(executetop);
	GLOBAL_POINTER(executebot);
#endif
	append_global_line("search_regexp = %p", (void *)&search_regexp);
	for (size_t i = 0; i < sizeof(regmatches) / sizeof(regmatches[0]); i++) {
		append_global_line("regmatches[%zu] = {%lld, %lld}", i,
						   (long long)regmatches[i].rm_so, (long long)regmatches[i].rm_eo);
	}
	GLOBAL_INT(hilite_attribute);
#ifdef ENABLE_COLOR
	for (size_t i = 0; i < sizeof(color_combo) / sizeof(color_combo[0]); i++) {
		append_global_line("color_combo[%zu] = %p", i, (void *)color_combo[i]);
	}
#endif
	for (size_t i = 0; i < sizeof(interface_color_pair) / sizeof(interface_color_pair[0]); i++) {
		append_global_line("interface_color_pair[%zu] = %d", i, interface_color_pair[i]);
	}
	GLOBAL_STRING(homedir);
	GLOBAL_STRING(statedir);
#if defined(ENABLE_NANORC) || defined(ENABLE_HISTORIES)
	GLOBAL_STRING(startup_problem);
#endif
#ifdef ENABLE_NANORC
	GLOBAL_STRING(custom_nanorc);
	GLOBAL_STRING(commandname);
	GLOBAL_POINTER(planted_shortcut);
#endif
	GLOBAL_POINTER(first_new_binding);
	GLOBAL_POINTER(first_old_binding);
	GLOBAL_POINTER(last_old_binding);
	GLOBAL_BOOL(spotlighted);
	GLOBAL_SIZE(light_from_col);
	GLOBAL_SIZE(light_to_col);
	GLOBAL_STRING(exit_tag);
	GLOBAL_STRING(close_tag);

	append_shortcuts();
#ifdef ENABLE_NANORC
	append_rcfile_directives();
	append_rcfile_options();
#endif

	openfile->current = openfile->filetop;
	openfile->edittop = openfile->filetop;
	openfile->current_x = 0;
	openfile->cursor_row = 0;
	prepare_for_display();
}

#undef GLOBAL_BOOL
#undef GLOBAL_INT
#undef GLOBAL_SIZE
#undef GLOBAL_SSIZE
#undef GLOBAL_POINTER
#undef GLOBAL_STRING
#endif
