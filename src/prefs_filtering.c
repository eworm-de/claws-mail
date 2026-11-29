/*
 * Claws Mail -- a GTK based, lightweight, and fast e-mail client
 * Copyright (C) 1999-2025 the Claws Mail team and Hiroyuki Yamamoto
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

#ifdef HAVE_CONFIG_H
#  include "config.h"
#include "claws-features.h"
#endif

#include "defs.h"

#include <glib.h>
#include <glib/gi18n.h>
#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#include "main.h"
#include "prefs_gtk.h"
#include "prefs_matcher.h"
#include "prefs_filtering.h"
#include "prefs_common.h"
#include "mainwindow.h"
#include "foldersel.h"
#include "manage_window.h"
#include "inc.h"
#include "utils.h"
#include "gtkutils.h"
#include "alertpanel.h"
#include "folder.h"
#include "folder_item_prefs.h"
#include "filtering.h"
#include "addr_compl.h"
#include "manual.h"
#include "combobox.h"
#include "menu.h"
#include "account.h"

#include "matcher_parser.h"
#include "matcher.h"
#include "prefs_filtering_action.h"

enum {
	PREFS_FILTERING_ENABLED,
	PREFS_FILTERING_NAME,
	PREFS_FILTERING_ACCOUNT_ID,
	PREFS_FILTERING_ACCOUNT_NAME,
	PREFS_FILTERING_RULE,
	PREFS_FILTERING_PROP,
	N_PREFS_FILTERING_COLUMNS
};

enum {
	PREFS_FILTERING_SEARCH_ANY,
	PREFS_FILTERING_SEARCH_NAME,
	PREFS_FILTERING_SEARCH_ACCOUNT,
	PREFS_FILTERING_SEARCH_RULE,
	/* the entries of the search combo box after the scopes */
	PREFS_FILTERING_SEARCH_SEPARATOR,
	PREFS_FILTERING_SEARCH_REMEMBER,
	PREFS_FILTERING_SEARCH_CASE,
	PREFS_FILTERING_SEARCH_REGEXP,
	PREFS_FILTERING_SEARCH_WORD
};

/* the search text with the search options, prepared once per search */
typedef struct _PrefsFilteringSearch {
	gchar *key;		/* lowercased unless case sensitive (plain text) */
	gboolean regexp;
	gboolean word;
	gboolean case_sensitive;
	regex_t preg;		/* compiled when regexp */
	gboolean valid;		/* FALSE: the regular expression is invalid */
} PrefsFilteringSearch;

/* columns of the search combo box model */
enum {
	SEARCH_COMBO_TEXT,
	SEARCH_COMBO_ACTION,
	SEARCH_COMBO_HAS_CHECK,
	SEARCH_COMBO_CHECKED,
	N_SEARCH_COMBO_COLUMNS
};

struct _Filtering {
	GtkWidget *window;

	GtkWidget *help_btn;
	GtkWidget *ok_btn;
	GtkWidget *edit_table;
	GtkWidget *reg_btn;
	GtkWidget *subst_btn;
	GtkWidget *clear_btn;
	GtkWidget *name_entry;
	GtkWidget *account_label;
	GtkWidget *account_combobox;
	GtkListStore *account_combobox_list;
	GtkWidget *cond_entry;
	GtkWidget *action_entry;

	GtkWidget *cond_list_view;

	GtkWidget *search_entry;
	GtkWidget *search_scope_combo;
	GtkWidget *search_prev_btn;
	GtkWidget *search_next_btn;
	GtkWidget *search_count_label;

	GtkTreeViewColumn *account_name_column;
};

typedef struct _Filtering Filtering;

static Filtering  filtering;

static GSList ** p_processing_list = NULL;

/* session clipboard of copied rules (deep-copied FilteringProp*), shared across
   the modal, single-instance dialog's successive openings so rules can be
   copied or moved between filtering/processing contexts */
static GtkutListClip filtering_clip = { NULL, (GDestroyNotify)filteringprop_free };
static gboolean cur_per_account = FALSE;

/* Cut is deferred and transactional: Cut only buffers the rules (removing
   nothing) and flags the clipboard as a "cut", remembering the source list;
   Paste arms the move; the source rules are removed and re-serialized only when
   the target dialog is closed with OK (prefs_filtering_ok -> commit_cut). So a
   Cancel, a forgotten paste, a crash or quitting Claws never lose data -- the
   source is untouched until the move commits. */
static gboolean clip_is_cut = FALSE;      /* buffer holds a cut (pending move) */
static GSList **clip_source_global = NULL; /* global source list (never freed) */
static gchar *clip_source_id = NULL;       /* folder source, kept by identifier so
                                              it is re-resolved (never dereferenced
                                              stale) at commit time */
static gboolean pending_cut_commit = FALSE; /* a paste in this dialog armed it */

/* widget creating functions */
static void prefs_filtering_create		(void);

static void prefs_filtering_set_dialog	(const gchar *header,
					 const gchar *key);
static void prefs_filtering_set_list	(void);

/* callback functions */
static gboolean prefs_filtering_list_key_pressed(GtkWidget *widget,
						 GdkEventKey *event,
						 gpointer data);
static gboolean prefs_filtering_search_row_match(GtkTreeModel *model,
						GtkTreeIter *iter, gint scope,
						PrefsFilteringSearch *search);
static void prefs_filtering_search_move		(gboolean forward,
						 gboolean include_current);
static void prefs_filtering_search_changed_cb	(GtkSearchEntry *entry,
						 gpointer data);
static void prefs_filtering_search_next_cb	(GtkSearchEntry *entry,
						 gpointer data);
static void prefs_filtering_search_prev_cb	(GtkSearchEntry *entry,
						 gpointer data);
static GtkWidget *prefs_filtering_search_combo_create(void);
static void prefs_filtering_search_scope_cb	(GtkComboBox *combo,
						 gpointer data);
static void prefs_filtering_search_update_feedback(void);
static void prefs_filtering_search_reserve_label_width(GtkWidget *label);
static void prefs_filtering_search_prev_btn_cb	(GtkButton *button,
						 gpointer data);
static void prefs_filtering_search_next_btn_cb	(GtkButton *button,
						 gpointer data);
static void prefs_filtering_register_cb	(gpointer action, gpointer data);
static void prefs_filtering_substitute_cb	(gpointer action, gpointer data);
static void prefs_filtering_delete_cb	(gpointer action, gpointer data);
static void prefs_filtering_delete_all_cb(gpointer action, gpointer data);
static void prefs_filtering_clear_cb(gpointer action, gpointer data);
static void prefs_filtering_duplicate_cb(gpointer action, gpointer data);
static void prefs_filtering_enable_cb	(gpointer action, gpointer data);
static void prefs_filtering_disable_cb	(gpointer action, gpointer data);
static void prefs_filtering_cut_cb	(gpointer action, gpointer data);
static void prefs_filtering_copy_cb	(gpointer action, gpointer data);
static void prefs_filtering_paste_cb	(gpointer action, gpointer data);
static void prefs_filtering_top		(gpointer action, gpointer data);
static void prefs_filtering_page_up	(gpointer action, gpointer data);
static void prefs_filtering_up		(gpointer action, gpointer data);
static void prefs_filtering_down	(gpointer action, gpointer data);
static void prefs_filtering_page_down	(gpointer action, gpointer data);
static void prefs_filtering_bottom	(gpointer action, gpointer data);
static gint prefs_filtering_deleted	(GtkWidget	*widget,
					 GdkEventAny	*event,
					 gpointer	 data);
static void prefs_filtering_row_selected(GtkTreeSelection *selection,
					 GtkTreeView *list_view);
static gboolean prefs_filtering_key_pressed(GtkWidget	*widget,
					 GdkEventKey	*event,
					 gpointer	 data);
static void prefs_filtering_cancel	(gpointer action, gpointer data);
static void prefs_filtering_ok		(gpointer action, gpointer data);

static void prefs_filtering_condition_define	(gpointer action, gpointer data);
static void prefs_filtering_action_define	(gpointer action, gpointer data);
static gint prefs_filtering_list_view_set_row	(gint row, FilteringProp * prop);
					  
static void prefs_filtering_reset_dialog	(void);
static gboolean prefs_filtering_rename_tag_func(GNode *node, gpointer data);
static gboolean prefs_filtering_rename_path_func(GNode *node, gpointer data);
static gboolean prefs_filtering_delete_path_func(GNode *node, gpointer data);

static void delete_path(GSList ** p_filters, const gchar * path);


static GtkListStore* prefs_filtering_create_data_store	(void);
static gint prefs_filtering_list_view_insert_rule	(GtkListStore *list_store,
							 gint row,
							 gboolean enabled,
							 const gchar *name,
							 gint account_id,
							 const gchar *account_name,
							 const gchar *rule, 
							 gboolean prop);
static gchar *prefs_filtering_list_view_get_rule	(GtkWidget *list, 
							 gint row);
static void prefs_filtering_list_view_get_rule_info	(GtkWidget *list, 
							 gint row,
							 gboolean *enabled,
							 gchar **name,
							 gint *account_id);

static GtkWidget *prefs_filtering_list_view_create	(void);
static void prefs_filtering_create_list_view_columns	(GtkWidget *list_view);

static void prefs_filtering_select_row(GtkTreeView *list_view, GtkTreePath *path);

static void prefs_filtering_account_option_menu_populate(void);

static gulong signal_id = 0; /* filtering.help_btn clicked signal */

static int modified = FALSE;

void prefs_filtering_open(GSList ** p_processing,
			  const gchar *title,
			  const gchar *help_url_anchor,
			  const gchar *header,
			  const gchar *key,
			  gboolean per_account_filtering)
{
	if (prefs_rc_is_readonly(FILTERING_RC))
		return;

	inc_lock();

	if (!filtering.window) {
		prefs_filtering_create();
	} else {
		gtk_list_store_clear(filtering.account_combobox_list);
		prefs_filtering_account_option_menu_populate();
	}

	gtk_tree_view_column_set_visible(filtering.account_name_column,
									 per_account_filtering);

	manage_window_set_transient(GTK_WINDOW(filtering.window));
	gtk_widget_grab_focus(filtering.ok_btn);
	
	if (title != NULL)
		gtk_window_set_title(GTK_WINDOW(filtering.window), title);
	else
		gtk_window_set_title (GTK_WINDOW(filtering.window),
				      _("Filtering/Processing configuration"));

	if (help_url_anchor != NULL) {
		if (signal_id != 0) {
			g_signal_handler_disconnect(
					G_OBJECT(filtering.help_btn),
					signal_id);
		}

		signal_id = g_signal_connect(G_OBJECT(filtering.help_btn),
				"clicked",
				G_CALLBACK(manual_open_with_anchor_cb),
				(gchar*)help_url_anchor);
	}
	else {
		gtk_widget_set_sensitive(filtering.help_btn, FALSE);
	}

        p_processing_list = p_processing;
        cur_per_account = per_account_filtering;
        pending_cut_commit = FALSE;   /* fresh session: no move armed yet */
        
	prefs_filtering_set_dialog(header, key);
	if (per_account_filtering) {
		gtk_widget_show(filtering.account_label);
		gtk_widget_show(filtering.account_combobox);
	} else {
		gtk_widget_hide(filtering.account_label);
		gtk_widget_hide(filtering.account_combobox);
		combobox_select_by_data(GTK_COMBO_BOX(filtering.account_combobox), 0);
	}

	gtk_widget_show(filtering.window);
	gtk_window_set_modal(GTK_WINDOW(filtering.window), TRUE);

	start_address_completion(NULL);
}

static void prefs_filtering_size_allocate_cb(GtkWidget *widget,
					 GtkAllocation *allocation)
{
	cm_return_if_fail(allocation != NULL);

	gtk_window_get_size(GTK_WINDOW(widget),
		&prefs_common.filteringwin_width, &prefs_common.filteringwin_height);
}

/* prefs_filtering_close() - just to have one common exit point */
static void prefs_filtering_close(void)
{
	GtkListStore *store;

	end_address_completion();

	/* the search is kept for the next opening only if asked */
	if (!prefs_common.filtering_search_remember)
		gtk_entry_set_text(GTK_ENTRY(filtering.search_entry), "");

	store = GTK_LIST_STORE(gtk_tree_view_get_model(GTK_TREE_VIEW
				(filtering.cond_list_view)));
	gtk_list_store_clear(store);
	gtk_widget_hide(filtering.window);
	gtk_window_set_modal(GTK_WINDOW(filtering.window), FALSE);
	inc_unlock();
}

static void prefs_filtering_account_option_menu_populate(void)
{
	GList *accounts = NULL;
	GtkTreeIter iter;

	accounts = account_get_list();

	cm_return_if_fail(accounts != NULL);

	COMBOBOX_ADD(filtering.account_combobox_list, C_("Filtering Account Menu", "All"), 0);
	COMBOBOX_ADD(filtering.account_combobox_list, NULL, 0);
	for (; accounts != NULL; accounts = accounts->next) {
		PrefsAccount *ac = (PrefsAccount *)accounts->data;

		COMBOBOX_ADD_ESCAPED(filtering.account_combobox_list, ac->account_name, ac->account_id);
	}
}

static GtkWidget *prefs_filtering_account_option_menu(Filtering *filtering)
{
	GtkWidget *optmenu = NULL;
	GtkWidget *optmenubox = NULL;
	GtkListStore *menu = NULL;
	
	optmenubox = gtk_event_box_new();
	optmenu = gtkut_sc_combobox_create(optmenubox, FALSE);
	menu = GTK_LIST_STORE(gtk_combo_box_get_model(GTK_COMBO_BOX(optmenu)));

	filtering->account_combobox = optmenu;
	filtering->account_combobox_list = menu;

	prefs_filtering_account_option_menu_populate();

	return optmenubox;
}

static void prefs_filtering_create(void)
{
	GtkWidget *window;
	GtkWidget *vbox;
	GtkWidget *help_btn;
	GtkWidget *cancel_btn;
	GtkWidget *ok_btn;
	GtkWidget *confirm_area;

	GtkWidget *vbox1;
	GtkWidget *reg_hbox;
	GtkWidget *arrow;
	GtkWidget *btn_hbox;

	GtkWidget *name_label;
	GtkWidget *name_entry;
	GtkWidget *account_label;
	GtkWidget *account_opt_menu;
	GtkWidget *cond_label;
	GtkWidget *cond_entry;
	GtkWidget *cond_btn;
	GtkWidget *action_label;
	GtkWidget *action_entry;
	GtkWidget *action_btn;

	GtkWidget *reg_btn;
	GtkWidget *subst_btn;
	GtkWidget *del_btn;
	GtkWidget *clear_btn;

	GtkWidget *search_hbox;
	GtkWidget *search_label;
	GtkWidget *search_entry;
	GtkWidget *search_scope_combo;
	GtkWidget *search_nav_box;
	GtkWidget *search_spacer;
	GtkSizeGroup *search_sizegroup;
	GtkWidget *search_prev_btn;
	GtkWidget *search_next_btn;
	GtkWidget *search_count_label;

	GtkWidget *cond_hbox;
	GtkWidget *cond_scrolledwin;
	GtkWidget *cond_list_view;

	GtkWidget *btn_vbox;
	GtkWidget *top_btn;
	GtkWidget *up_btn;
	GtkWidget *down_btn;
#ifndef GENERIC_UMPC
	GtkWidget *page_up_btn;
	GtkWidget *page_down_btn;
#endif
	GtkWidget *bottom_btn;
	GtkWidget *table;
	static GdkGeometry geometry;

	debug_print("Creating filtering configuration window...\n");

	window = gtkut_window_new(GTK_WINDOW_TOPLEVEL, "prefs_filtering");
	gtk_container_set_border_width (GTK_CONTAINER (window), 8);
	gtk_window_set_position (GTK_WINDOW (window), GTK_WIN_POS_CENTER);
	gtk_window_set_resizable(GTK_WINDOW (window), TRUE);
	gtk_window_set_type_hint(GTK_WINDOW(window), GDK_WINDOW_TYPE_HINT_DIALOG);

	vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_widget_show (vbox);
	gtk_container_add (GTK_CONTAINER (window), vbox);

	gtkut_stock_button_set_create_with_help(&confirm_area, &help_btn,
			&cancel_btn, NULL, _("_Cancel"),
			&ok_btn, NULL, _("_OK"),
			NULL, NULL, NULL);
	gtk_widget_show (confirm_area);
	gtk_box_pack_end (GTK_BOX(vbox), confirm_area, FALSE, FALSE, 0);
	gtk_widget_grab_default (ok_btn);

	gtk_window_set_title (GTK_WINDOW(window),
			      	    _("Filtering/Processing configuration"));

	g_signal_connect(G_OBJECT(window), "delete_event",
			 G_CALLBACK(prefs_filtering_deleted), NULL);
	g_signal_connect(G_OBJECT(window), "size_allocate",
			 G_CALLBACK(prefs_filtering_size_allocate_cb), NULL);
	g_signal_connect(G_OBJECT(window), "key_press_event",
			 G_CALLBACK(prefs_filtering_key_pressed), NULL);
	MANAGE_WINDOW_SIGNALS_CONNECT (window);
	g_signal_connect(G_OBJECT(ok_btn), "clicked",
			 G_CALLBACK(prefs_filtering_ok), NULL);
	g_signal_connect(G_OBJECT(cancel_btn), "clicked",
			 G_CALLBACK(prefs_filtering_cancel), NULL);

	vbox1 = gtk_box_new(GTK_ORIENTATION_VERTICAL, VSPACING);
	gtk_widget_show (vbox1);
	gtk_box_pack_start (GTK_BOX (vbox), vbox1, FALSE, TRUE, 0);
	gtk_container_set_border_width (GTK_CONTAINER (vbox1), 2);

	table = gtk_grid_new();
	gtk_widget_show(table);
	gtk_grid_set_row_spacing(GTK_GRID(table), VSPACING_NARROW_2);
	gtk_grid_set_column_spacing(GTK_GRID(table), 4);
	gtk_box_pack_start (GTK_BOX (vbox1), table, TRUE, TRUE, 0);

	name_label = gtk_label_new (_("Name"));
	gtk_widget_show (name_label);
	gtk_label_set_xalign (GTK_LABEL (name_label), 1.0);
	gtk_grid_attach(GTK_GRID(table), name_label, 0, 0, 1, 1);

	name_entry = gtk_entry_new ();
	gtk_widget_show (name_entry);
	gtk_grid_attach(GTK_GRID(table), name_entry, 1, 0, 1, 1);
	gtk_widget_set_hexpand(name_entry, TRUE);
	gtk_widget_set_halign(name_entry, GTK_ALIGN_FILL);

	account_label = gtk_label_new (_("Account"));
	gtk_widget_show (account_label);
	gtk_label_set_xalign (GTK_LABEL (account_label), 1.0);
	gtk_grid_attach(GTK_GRID(table), account_label, 0, 1, 1, 1);

	account_opt_menu = prefs_filtering_account_option_menu(&filtering);
	gtk_widget_show (account_opt_menu);
	gtk_grid_attach(GTK_GRID(table), account_opt_menu, 1, 1, 1, 1);
	combobox_select_by_data(GTK_COMBO_BOX(filtering.account_combobox), 0);

	cond_label = gtk_label_new (_("Condition"));
	gtk_widget_show (cond_label);
	gtk_label_set_xalign (GTK_LABEL (cond_label), 1.0);
	gtk_grid_attach(GTK_GRID(table), cond_label, 0, 2, 1, 1);

	cond_entry = gtk_entry_new ();
	gtk_widget_show (cond_entry);
	gtk_grid_attach(GTK_GRID(table), cond_entry, 1, 2, 1, 1);
	gtk_widget_set_hexpand(cond_entry, TRUE);
	gtk_widget_set_halign(cond_entry, GTK_ALIGN_FILL);

	cond_btn =  gtk_button_new_with_mnemonic (_(" Def_ine... "));
	gtk_widget_show (cond_btn);
	gtk_grid_attach(GTK_GRID(table), cond_btn, 2, 2, 1, 1);
	g_signal_connect(G_OBJECT (cond_btn), "clicked",
			 G_CALLBACK(prefs_filtering_condition_define),
			 NULL);

	action_label = gtk_label_new (_("Action"));
	gtk_widget_show (action_label);
	gtk_label_set_xalign (GTK_LABEL (action_label), 1.0);
	gtk_grid_attach(GTK_GRID(table), action_label, 0, 3, 1, 1);

	action_entry = gtk_entry_new ();
	gtk_widget_show (action_entry);
	gtk_grid_attach(GTK_GRID(table), action_entry, 1, 3, 1, 1);
	gtk_widget_set_hexpand(action_entry, TRUE);
	gtk_widget_set_halign(action_entry, GTK_ALIGN_FILL);

	action_btn =  gtk_button_new_with_mnemonic (_(" De_fine... "));
	gtk_widget_show (action_btn);
	gtk_grid_attach(GTK_GRID(table), action_btn, 2, 3, 1, 1);
	g_signal_connect(G_OBJECT (action_btn), "clicked",
			 G_CALLBACK(prefs_filtering_action_define),
			 NULL);
			 
	/* register / substitute / delete */
	reg_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	gtk_widget_show (reg_hbox);
	gtk_box_pack_start (GTK_BOX (vbox1), reg_hbox, FALSE, FALSE, 0);

	arrow = gtk_image_new_from_icon_name("pan-down-symbolic", GTK_ICON_SIZE_MENU);
	gtk_widget_show (arrow);
	gtk_box_pack_start (GTK_BOX (reg_hbox), arrow, FALSE, FALSE, 0);
	gtk_widget_set_size_request (arrow, -1, 16);

	btn_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	gtk_widget_show (btn_hbox);
	gtk_box_pack_start (GTK_BOX (reg_hbox), btn_hbox, FALSE, FALSE, 0);

	reg_btn = gtkut_stock_button("list-add", _("_Add"));
	gtk_widget_show (reg_btn);
	gtk_box_pack_start (GTK_BOX (btn_hbox), reg_btn, FALSE, TRUE, 0);
	g_signal_connect(G_OBJECT (reg_btn), "clicked",
			 G_CALLBACK(prefs_filtering_register_cb), NULL);
	CLAWS_SET_TIP(reg_btn,
			_("Append the new rule above to the list"));

	subst_btn = gtkut_stock_button("edit-redo", _("_Replace"));
	gtk_widget_show (subst_btn);
	gtk_box_pack_start (GTK_BOX (btn_hbox), subst_btn, FALSE, TRUE, 0);
	g_signal_connect(G_OBJECT (subst_btn), "clicked",
			 G_CALLBACK(prefs_filtering_substitute_cb),
			 NULL);
	CLAWS_SET_TIP(subst_btn,
			_("Replace the selected rule in list with the rule above"));

	del_btn = gtkut_stock_button("edit-delete", _("D_elete"));
	gtk_box_pack_start (GTK_BOX (btn_hbox), del_btn, FALSE, TRUE, 0);
	g_signal_connect(G_OBJECT (del_btn), "clicked",
			G_CALLBACK(prefs_filtering_delete_cb), NULL);
	CLAWS_SET_TIP(del_btn,
			_("Delete the selected rule(s) from the list"));

	clear_btn = gtkut_stock_button("edit-clear", _("C_lear"));
	gtk_widget_show (clear_btn);
	gtk_box_pack_start (GTK_BOX (btn_hbox), clear_btn, FALSE, TRUE, 0);
	g_signal_connect(G_OBJECT (clear_btn), "clicked",
			G_CALLBACK(prefs_filtering_clear_cb), NULL);
	CLAWS_SET_TIP(clear_btn,
			_("Clear all the input fields in the dialog"));

	/* the whole edit-field area (the Name/Account/Condition/Action grid,
	   including its Define buttons) plus Add/Replace/Clear are greyed while
	   several rules are selected (bulk mode); their sensitivity is maintained
	   in prefs_filtering_row_selected() */
	filtering.edit_table = table;
	filtering.reg_btn = reg_btn;
	filtering.subst_btn = subst_btn;
	filtering.clear_btn = clear_btn;
	gtk_widget_set_sensitive(subst_btn, FALSE);

	/* incremental search bar, right-aligned above the rules list; jumps to
	 * (selects) the next matching rule without hiding any row, so the rule
	 * order and the move up/down logic are left untouched */
	search_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_show (search_hbox);
	gtk_box_pack_start (GTK_BOX (vbox), search_hbox, FALSE, FALSE, 0);

	/* packed with pack_end, i.e. right to left: a spacer standing in for the
	   reorder button column (so the bar ends where the rules list ends, not at
	   the dialog border), then the nav buttons, the match counter and the
	   entry. The spacer is tied to the button column's width further down. */
	search_spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_show (search_spacer);
	gtk_box_pack_end (GTK_BOX (search_hbox), search_spacer, FALSE, FALSE, 0);

	/* packed with pack_end, i.e. right to left: the nav buttons sit at the
	   right edge, then the match counter, then the entry */
	search_nav_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(search_nav_box),
				    GTK_STYLE_CLASS_LINKED);
	gtk_widget_show (search_nav_box);
	gtk_box_pack_end (GTK_BOX (search_hbox), search_nav_box, FALSE, FALSE, 0);

	search_prev_btn = gtk_button_new();
	gtk_button_set_image(GTK_BUTTON(search_prev_btn),
			gtk_image_new_from_icon_name("go-up", GTK_ICON_SIZE_BUTTON));
	gtk_widget_set_sensitive(search_prev_btn, FALSE);
	gtk_widget_show (search_prev_btn);
	gtk_box_pack_start (GTK_BOX (search_nav_box), search_prev_btn, FALSE, FALSE, 0);
	CLAWS_SET_TIP(search_prev_btn, _("Previous match (Shift+Ctrl+G)"));
	g_signal_connect(G_OBJECT (search_prev_btn), "clicked",
			 G_CALLBACK(prefs_filtering_search_prev_btn_cb), NULL);

	search_next_btn = gtk_button_new();
	gtk_button_set_image(GTK_BUTTON(search_next_btn),
			gtk_image_new_from_icon_name("go-down", GTK_ICON_SIZE_BUTTON));
	gtk_widget_set_sensitive(search_next_btn, FALSE);
	gtk_widget_show (search_next_btn);
	gtk_box_pack_start (GTK_BOX (search_nav_box), search_next_btn, FALSE, FALSE, 0);
	CLAWS_SET_TIP(search_next_btn, _("Next match (Ctrl+G)"));
	g_signal_connect(G_OBJECT (search_next_btn), "clicked",
			 G_CALLBACK(prefs_filtering_search_next_btn_cb), NULL);

	search_count_label = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(search_count_label), 1.0);
	prefs_filtering_search_reserve_label_width(search_count_label);
	gtk_widget_show (search_count_label);
	gtk_box_pack_end (GTK_BOX (search_hbox), search_count_label, FALSE, FALSE, 0);

	search_entry = gtk_search_entry_new();
	gtk_widget_show (search_entry);
	gtk_box_pack_end (GTK_BOX (search_hbox), search_entry, FALSE, FALSE, 0);
	CLAWS_SET_TIP(search_entry,
			_("Type to jump to the next matching rule; press Enter or Ctrl+G "
			  "for the next match, Shift+Ctrl+G for the previous one"));
	g_signal_connect(G_OBJECT (search_entry), "search-changed",
			 G_CALLBACK(prefs_filtering_search_changed_cb), NULL);
	g_signal_connect(G_OBJECT (search_entry), "activate",
			 G_CALLBACK(prefs_filtering_search_next_cb), NULL);
	g_signal_connect(G_OBJECT (search_entry), "next-match",
			 G_CALLBACK(prefs_filtering_search_next_cb), NULL);
	g_signal_connect(G_OBJECT (search_entry), "previous-match",
			 G_CALLBACK(prefs_filtering_search_prev_cb), NULL);

	search_scope_combo = prefs_filtering_search_combo_create();
	gtk_box_pack_end (GTK_BOX (search_hbox), search_scope_combo, FALSE, FALSE, 0);
	CLAWS_SET_TIP(search_scope_combo,
			_("Which column(s) to search in, and search options"));
	g_signal_connect(G_OBJECT (search_scope_combo), "changed",
			 G_CALLBACK(prefs_filtering_search_scope_cb), NULL);

	search_label = gtk_label_new(_("Find:"));
	gtk_widget_show (search_label);
	gtk_box_pack_end (GTK_BOX (search_hbox), search_label, FALSE, FALSE, 0);

	cond_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_show (cond_hbox);
	gtk_box_pack_start (GTK_BOX (vbox), cond_hbox, TRUE, TRUE, 0);

	cond_scrolledwin = gtk_scrolled_window_new (NULL, NULL);
	gtk_widget_show (cond_scrolledwin);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(cond_scrolledwin),
					    GTK_SHADOW_ETCHED_IN);
	gtk_widget_set_size_request (cond_scrolledwin, -1, 150);
	gtk_box_pack_start (GTK_BOX (cond_hbox), cond_scrolledwin,
			    TRUE, TRUE, 0);
	gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (cond_scrolledwin),
					GTK_POLICY_AUTOMATIC,
					GTK_POLICY_AUTOMATIC);

	cond_list_view = prefs_filtering_list_view_create(); 	
	gtk_widget_show (cond_list_view);
	gtk_container_add (GTK_CONTAINER (cond_scrolledwin), cond_list_view);

	btn_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_show (btn_vbox);
	gtk_box_pack_start (GTK_BOX (cond_hbox), btn_vbox, FALSE, FALSE, 0);

	/* keep the search bar's right edge level with the rules list: the spacer
	   above takes the same width as this button column, and the 8px spacing of
	   both boxes then matches too */
	search_sizegroup = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	gtk_size_group_add_widget(search_sizegroup, search_spacer);
	gtk_size_group_add_widget(search_sizegroup, btn_vbox);
	g_object_set_data_full(G_OBJECT(search_hbox), "search-sizegroup",
			       search_sizegroup, g_object_unref);

	top_btn = gtkut_stock_button("go-top", _("_Top"));
	gtk_widget_show (top_btn);
	gtk_box_pack_start (GTK_BOX (btn_vbox), top_btn, FALSE, FALSE, 0);
	g_signal_connect(G_OBJECT (top_btn), "clicked",
			 G_CALLBACK(prefs_filtering_top), NULL);
	CLAWS_SET_TIP(top_btn,
			_("Move the selected rule(s) to the top"));

#ifndef GENERIC_UMPC
	page_up_btn = gtk_button_new_with_mnemonic (_("Page u_p"));
	gtk_button_set_image(GTK_BUTTON(page_up_btn),
			gtk_image_new_from_icon_name("go-up-symbolic",GTK_ICON_SIZE_BUTTON));
	gtk_widget_show (page_up_btn);
	gtk_box_pack_start (GTK_BOX (btn_vbox), page_up_btn, FALSE, FALSE, 0);
	g_signal_connect(G_OBJECT (page_up_btn), "clicked",
			 G_CALLBACK(prefs_filtering_page_up), NULL);
	CLAWS_SET_TIP(page_up_btn,
			_("Move the selected rule(s) one page up"));
#endif

	up_btn = gtkut_stock_button("go-up", _("_Up"));
	gtk_widget_show (up_btn);
	gtk_box_pack_start (GTK_BOX (btn_vbox), up_btn, FALSE, FALSE, 0);
	g_signal_connect(G_OBJECT (up_btn), "clicked",
			 G_CALLBACK(prefs_filtering_up), NULL);
	CLAWS_SET_TIP(up_btn,
			_("Move the selected rule(s) up"));

	down_btn = gtkut_stock_button("go-down", _("_Down"));
	gtk_widget_show (down_btn);
	gtk_box_pack_start (GTK_BOX (btn_vbox), down_btn, FALSE, FALSE, 0);
	g_signal_connect(G_OBJECT (down_btn), "clicked",
			 G_CALLBACK(prefs_filtering_down), NULL);
	CLAWS_SET_TIP(down_btn,
			_("Move the selected rule(s) down"));

#ifndef GENERIC_UMPC
	page_down_btn = gtk_button_new_with_mnemonic (_("Page dow_n"));
	gtk_button_set_image(GTK_BUTTON(page_down_btn),
			gtk_image_new_from_icon_name("go-down-symbolic",GTK_ICON_SIZE_BUTTON));
	gtk_widget_show (page_down_btn);
	gtk_box_pack_start (GTK_BOX (btn_vbox), page_down_btn, FALSE, FALSE, 0);
	g_signal_connect(G_OBJECT (page_down_btn), "clicked",
			 G_CALLBACK(prefs_filtering_page_down), NULL);
	CLAWS_SET_TIP(page_down_btn,
			_("Move the selected rule(s) one page down"));
#endif

	bottom_btn = gtkut_stock_button("go-bottom", _("_Bottom"));
	gtk_widget_show (bottom_btn);
	gtk_box_pack_start (GTK_BOX (btn_vbox), bottom_btn, FALSE, FALSE, 0);
	g_signal_connect(G_OBJECT (bottom_btn), "clicked",
			 G_CALLBACK(prefs_filtering_bottom), NULL);
	CLAWS_SET_TIP(bottom_btn,
			_("Move the selected rule(s) to the bottom"));

	if (!geometry.min_height) {
		geometry.min_width = 500;
		geometry.min_height = 460;
	}

	gtk_window_set_geometry_hints(GTK_WINDOW(window), NULL, &geometry,
				      GDK_HINT_MIN_SIZE);
	gtk_window_set_default_size(GTK_WINDOW(window), prefs_common.filteringwin_width,
				    prefs_common.filteringwin_height);

	gtk_widget_show_all(window);

	filtering.window    = window;
	filtering.help_btn = help_btn;
	filtering.ok_btn = ok_btn;

	filtering.name_entry     = name_entry;
	filtering.cond_entry     = cond_entry;
	filtering.action_entry   = action_entry;
	filtering.cond_list_view = cond_list_view;
	filtering.search_entry   = search_entry;
	filtering.search_scope_combo = search_scope_combo;
	filtering.search_prev_btn = search_prev_btn;
	filtering.search_next_btn = search_next_btn;
	filtering.search_count_label = search_count_label;
	filtering.account_label  = account_label;
}

static void rename_tag(GSList * filters,
			const gchar * old_tag, const gchar * new_tag);

void prefs_filtering_rename_tag(const gchar *old_tag, const gchar *new_tag)
{
	GList * cur;
	const gchar *tags[2] = {NULL, NULL};
	tags[0] = old_tag;
	tags[1] = new_tag;
	for (cur = folder_get_list() ; cur != NULL ; cur = g_list_next(cur)) {
		Folder *folder;
		folder = (Folder *) cur->data;
		g_node_traverse(folder->node, G_PRE_ORDER, G_TRAVERSE_ALL, -1,
				prefs_filtering_rename_tag_func, tags);
	}
        
	rename_tag(pre_global_processing, old_tag, new_tag);
	rename_tag(post_global_processing, old_tag, new_tag);
	rename_tag(filtering_rules, old_tag, new_tag);
        
	prefs_matcher_write_config();
}


static void rename_path(GSList * filters,
			const gchar * old_path, const gchar * new_path);

void prefs_filtering_rename_path(const gchar *old_path, const gchar *new_path)
{
	GList * cur;
	const gchar *paths[2] = {NULL, NULL};
	paths[0] = old_path;
	paths[1] = new_path;
	for (cur = folder_get_list() ; cur != NULL ; cur = g_list_next(cur)) {
		Folder *folder;
		folder = (Folder *) cur->data;
		g_node_traverse(folder->node, G_PRE_ORDER, G_TRAVERSE_ALL, -1,
				prefs_filtering_rename_path_func, paths);
	}
        
	rename_path(pre_global_processing, old_path, new_path);
	rename_path(post_global_processing, old_path, new_path);
	rename_path(filtering_rules, old_path, new_path);
	/* keep clipboard rules' action destinations in sync with the rename */
	rename_path(filtering_clip.items, old_path, new_path);
	/* and follow a rename of the cut's source folder (itself or a parent) so a
	   pending move still commits to the right place */
	if (clip_source_id != NULL) {
		gsize oldlen = strlen(old_path);

		if (strcmp(clip_source_id, old_path) == 0) {
			g_free(clip_source_id);
			clip_source_id = g_strdup(new_path);
		} else if (strncmp(clip_source_id, old_path, oldlen) == 0
				&& clip_source_id[oldlen] == '/') {
			gchar *n = g_strconcat(new_path, clip_source_id + oldlen, NULL);

			g_free(clip_source_id);
			clip_source_id = n;
		}
	}

	prefs_matcher_write_config();
}

static void rename_path(GSList * filters,
			const gchar * old_path, const gchar * new_path)
{
        GSList * cur;

	for (cur = filters; cur != NULL; cur = cur->next) {
		FilteringProp   *filtering = (FilteringProp *)cur->data;
		filtering_action_list_rename_path(filtering->action_list,
						  old_path, new_path);
        }
}

static gboolean prefs_filtering_rename_path_func(GNode *node, gpointer data)
{
	GSList *filters;
	const gchar * old_path;
        const gchar * new_path;
        const gchar ** paths;
	FolderItem *item;
        
        paths = data;
	old_path = paths[0];
	new_path = paths[1];

	cm_return_val_if_fail(old_path != NULL, FALSE);
	cm_return_val_if_fail(new_path != NULL, FALSE);
	cm_return_val_if_fail(node != NULL, FALSE);

        item = node->data;
        if (!item || !item->prefs)
                return FALSE;
        filters = item->prefs->processing;

        rename_path(filters, old_path, new_path);

	return FALSE;
}

static void rename_tag(GSList * filters,
			const gchar * old_tag, const gchar * new_tag)
{
        GSList * action_cur;
        GSList * cur;

	for (cur = filters; cur != NULL; cur = cur->next) {
		FilteringProp   *filtering = (FilteringProp *)cur->data;
                
                for(action_cur = filtering->action_list ; action_cur != NULL ;
                    action_cur = action_cur->next) {

                        FilteringAction *action = action_cur->data;
                        
                        if (action->type != MATCHACTION_SET_TAG &&
			    action->type != MATCHACTION_UNSET_TAG)
				continue;
                        if (!action->destination)
				continue;
                        if (!strcmp(action->destination, old_tag)) {
				g_free(action->destination);
				action->destination = g_strdup(new_tag);
			}
                }
        }
}

static gboolean prefs_filtering_rename_tag_func(GNode *node, gpointer data)
{
	GSList *filters;
	const gchar * old_tag;
        const gchar * new_tag;
        const gchar ** tags;
	FolderItem *item;
        
        tags = data;
	old_tag = tags[0];
	new_tag = tags[1];

	cm_return_val_if_fail(old_tag != NULL, FALSE);
	cm_return_val_if_fail(new_tag != NULL, FALSE);
	cm_return_val_if_fail(node != NULL, FALSE);

        item = node->data;
        if (!item || !item->prefs)
                return FALSE;
        filters = item->prefs->processing;

        rename_tag(filters, old_tag, new_tag);

	return FALSE;
}

void prefs_filtering_delete_path(const gchar *path)
{
	GList * cur;
	for (cur = folder_get_list() ; cur != NULL ; cur = g_list_next(cur)) {
		Folder *folder;
		folder = (Folder *) cur->data;
		g_node_traverse(folder->node, G_PRE_ORDER, G_TRAVERSE_ALL, -1,
				prefs_filtering_delete_path_func, (gchar *)path);
	}
        delete_path(&pre_global_processing, path);
        delete_path(&post_global_processing, path);
        delete_path(&filtering_rules, path);
        /* also drop any clipboard rules whose action targets the deleted folder,
           so a later paste cannot introduce a rule with a stale destination. A
           deferred cut whose SOURCE folder is the deleted one needs no special
           handling here: prefs_filtering_commit_cut() re-resolves the source by
           identifier and safely finds nothing to remove. */
        delete_path(&filtering_clip.items, path);

	prefs_matcher_write_config();
}

static void delete_path(GSList ** p_filters, const gchar * path)
{
        GSList * filters;
        GSList * duplist;
	gchar *suffix;
	gint destlen;
	gint prefixlen;
	gint pathlen;
        GSList * action_cur;
	GSList * cur;
        
	filters = *p_filters;
	pathlen = strlen(path);
	duplist = g_slist_copy(filters);
	for (cur = duplist ; cur != NULL; cur = g_slist_next(cur)) {
		FilteringProp *filtering = (FilteringProp *) cur->data;
                
                for(action_cur = filtering->action_list ; action_cur != NULL ;
                    action_cur = action_cur->next) {
                
                        FilteringAction *action;
                        
                        action = action_cur->data;
                        
                        if (action->type == MATCHACTION_SET_TAG ||
			    action->type == MATCHACTION_UNSET_TAG)
				continue;
                        if (!action->destination) 
				continue;
                        
                        destlen = strlen(action->destination);
                        
                        if (destlen > pathlen) {
                                prefixlen = destlen - pathlen;
                                suffix = action->destination + prefixlen;
                                
                                if ((suffix && !strncmp(path, suffix, pathlen)) && filtering) {
                                        filters = g_slist_remove(filters, filtering);
                                        filteringprop_free(filtering);
                                        filtering = NULL;
                                }
                        } else if ((strcmp(action->destination, path) == 0) && filtering) {
                                filters = g_slist_remove(filters, filtering);
                                filteringprop_free(filtering);
                                filtering = NULL;
                        }
                }
        }                
	g_slist_free(duplist);
        
        * p_filters = filters;
}

static gboolean prefs_filtering_delete_path_func(GNode *node, gpointer data)
{
	const gchar *path = data;
	FolderItem *item;
        GSList ** p_filters;
	
	cm_return_val_if_fail(path != NULL, FALSE);
	cm_return_val_if_fail(node != NULL, FALSE);

        item = node->data;
        if (!item || !item->prefs)
                return FALSE;
        p_filters = &item->prefs->processing;
        
        delete_path(p_filters, path);

	return FALSE;
}

static void prefs_filtering_clear_list(GtkListStore *list_store)
{
	gtk_list_store_clear(list_store);

	/* add the place holder (New) at row 0 */
	prefs_filtering_list_view_insert_rule(list_store, -1, 
					      FALSE,
					      _("(New)"),
						  0,
					      _("(New)"),
					      _("(New)"),
					      FALSE);
}

static void prefs_filtering_set_dialog(const gchar *header, const gchar *key)
{
	GtkTreeView *list_view = GTK_TREE_VIEW(filtering.cond_list_view);
	GSList *cur;
	GSList * prefs_filtering;
	gchar *cond_str;
	GtkListStore *list_store;
	
	list_store = GTK_LIST_STORE(gtk_tree_view_get_model(list_view));
	prefs_filtering_clear_list(list_store);

        prefs_filtering = *p_processing_list;

	for(cur = prefs_filtering ; cur != NULL ; cur = g_slist_next(cur)) {
		FilteringProp * prop = (FilteringProp *) cur->data;
		gchar *account_name = NULL;

		if (prop->account_id > 0) {
			PrefsAccount *ac_prefs = account_find_from_id(prop->account_id);

			if (ac_prefs)
				account_name = ac_prefs->account_name;
		}
		if (account_name == NULL)
			account_name = (gchar *)C_("Filtering Account Menu", "All");

		cond_str = filteringprop_to_string(prop);
		subst_char(cond_str, '\t', ':');

		prefs_filtering_list_view_insert_rule(list_store, -1, 
						      prop->enabled,
						      prop->name,
							  prop->account_id,
							  account_name,
						      cond_str, TRUE);
		
		g_free(cond_str);
	}

	prefs_filtering_reset_dialog();

	if (header && key) {
		gchar * quoted_key;
		gchar *match_str;

		quoted_key = matcher_quote_str(key);
		
		match_str = g_strconcat(header, " ", get_matchparser_tab_str(MATCHTYPE_MATCHCASE),
					" \"", quoted_key, "\"", NULL);
		g_free(quoted_key);
		
		gtk_entry_set_text(GTK_ENTRY(filtering.cond_entry), match_str);
		g_free(match_str);

		/* only the count: selecting a matching rule would load it into
		   the edit fields, mixing it with the condition prepared above */
		prefs_filtering_search_update_feedback();
		return;
	}

	/* the search text is kept from the previous opening: search the
	   reloaded rules again (selects the first match) */
	prefs_filtering_search_move(TRUE, TRUE);
}

static void prefs_filtering_reset_dialog(void)
{
	gtk_entry_set_text(GTK_ENTRY(filtering.name_entry), "");
	combobox_select_by_data(GTK_COMBO_BOX(filtering.account_combobox), 0);
	gtk_entry_set_text(GTK_ENTRY(filtering.cond_entry), "");
	gtk_entry_set_text(GTK_ENTRY(filtering.action_entry), "");
}

/* Prepare a search for key with the current search options. */
static void prefs_filtering_search_init(PrefsFilteringSearch *search,
					const gchar *key)
{
	gchar *pattern;

	search->regexp = prefs_common.filtering_search_regexp;
	search->word = prefs_common.filtering_search_word;
	search->case_sensitive = prefs_common.filtering_search_case;
	search->valid = TRUE;

	if (search->regexp) {
		search->key = g_strdup(key);
		pattern = search->word ? matcher_word_regexp(key) : g_strdup(key);
		search->valid = (regcomp(&search->preg, pattern,
					 REG_NOSUB | REG_EXTENDED
					 | (search->case_sensitive ? 0 : REG_ICASE)) == 0);
		g_free(pattern);
	} else if (search->case_sensitive) {
		search->key = g_strdup(key);
	} else {
		search->key = g_utf8_strdown(key, -1);
	}
}

static void prefs_filtering_search_clear(PrefsFilteringSearch *search)
{
	if (search->regexp && search->valid)
		regfree(&search->preg);
	g_free(search->key);
	search->key = NULL;
}

static gboolean prefs_filtering_search_str_match(PrefsFilteringSearch *search,
						 const gchar *str)
{
	gchar *down;
	gboolean match;

	if (str == NULL || !search->valid)
		return FALSE;

	if (search->regexp)
		return regexec(&search->preg, str, 0, NULL, 0) == 0;

	down = search->case_sensitive ? NULL : g_utf8_strdown(str, -1);
	if (search->word)
		match = matcher_find_word(down ? down : str, search->key);
	else
		match = (strstr(down ? down : str, search->key) != NULL);
	g_free(down);

	return match;
}

static gboolean prefs_filtering_search_row_match(GtkTreeModel *model, GtkTreeIter *iter,
						gint scope, PrefsFilteringSearch *search)
{
	gboolean match = FALSE;
	gboolean has_prop = FALSE;
	gchar *name = NULL;
	gchar *account = NULL;
	gchar *rule = NULL;

	gtk_tree_model_get(model, iter,
			   PREFS_FILTERING_NAME, &name,
			   PREFS_FILTERING_ACCOUNT_NAME, &account,
			   PREFS_FILTERING_RULE, &rule,
			   PREFS_FILTERING_PROP, &has_prop,
			   -1);

	/* the first row is the "(New)" placeholder (PROP == FALSE); never match it */
	if (has_prop) {
		if ((scope == PREFS_FILTERING_SEARCH_ANY || scope == PREFS_FILTERING_SEARCH_NAME)
				&& prefs_filtering_search_str_match(search, name))
			match = TRUE;
		else if ((scope == PREFS_FILTERING_SEARCH_ANY || scope == PREFS_FILTERING_SEARCH_ACCOUNT)
				&& prefs_filtering_search_str_match(search, account))
			match = TRUE;
		else if ((scope == PREFS_FILTERING_SEARCH_ANY || scope == PREFS_FILTERING_SEARCH_RULE)
				&& prefs_filtering_search_str_match(search, rule))
			match = TRUE;
	}

	g_free(name);
	g_free(account);
	g_free(rule);

	return match;
}

static void prefs_filtering_search_move(gboolean forward, gboolean include_current)
{
	GtkTreeView *list_view = GTK_TREE_VIEW(filtering.cond_list_view);
	GtkTreeModel *model = gtk_tree_view_get_model(list_view);
	const gchar *key;
	gint scope;
	gint n_rows;
	gint cur;
	gint first;
	gint i;
	gint row;
	GtkTreeIter iter;
	PrefsFilteringSearch search;

	key = gtk_entry_get_text(GTK_ENTRY(filtering.search_entry));
	if (key == NULL || *key == '\0') {
		prefs_filtering_search_update_feedback();
		return;
	}

	n_rows = gtk_tree_model_iter_n_children(model, NULL);
	if (n_rows <= 0)
		return;

	prefs_filtering_search_init(&search, key);

	scope = gtk_combo_box_get_active(GTK_COMBO_BOX(filtering.search_scope_combo));
	if (scope < 0)
		scope = PREFS_FILTERING_SEARCH_ANY;

	cur = gtkut_list_view_get_single_selected_row(GTK_TREE_VIEW(filtering.cond_list_view));
	if (cur < 0)
		first = forward ? 0 : n_rows - 1;
	else if (include_current)
		first = cur;
	else
		first = forward ? cur + 1 : cur - 1;

	for (i = 0; i < n_rows; i++) {
		if (forward)
			row = (first + i) % n_rows;
		else
			row = ((first - i) % n_rows + n_rows) % n_rows;

		if (!gtk_tree_model_iter_nth_child(model, &iter, NULL, row))
			continue;

		if (prefs_filtering_search_row_match(model, &iter, scope, &search)) {
			GtkTreePath *path;

			prefs_filtering_search_clear(&search);
			gtkut_list_view_select_row(filtering.cond_list_view, row);
			path = gtk_tree_model_get_path(model, &iter);
			gtk_tree_view_scroll_to_cell(list_view, path, NULL, FALSE, 0.0, 0.0);
			gtk_tree_path_free(path);
			prefs_filtering_search_update_feedback();
			return;
		}
	}
	prefs_filtering_search_clear(&search);

	/* nothing matched: the selection stays where it is, the feedback says so */
	prefs_filtering_search_update_feedback();
}

static void prefs_filtering_search_changed_cb(GtkSearchEntry *entry, gpointer data)
{
	prefs_filtering_search_move(TRUE, TRUE);
}

static void prefs_filtering_search_next_cb(GtkSearchEntry *entry, gpointer data)
{
	prefs_filtering_search_move(TRUE, FALSE);
}

static void prefs_filtering_search_prev_cb(GtkSearchEntry *entry, gpointer data)
{
	prefs_filtering_search_move(FALSE, FALSE);
}

/* Give the count label the width of the widest text it shows, so that the
   search bar does not move when the text changes. */
static void prefs_filtering_search_reserve_label_width(GtkWidget *label)
{
	const gchar *texts[2];
	PangoLayout *layout;
	gint width;
	gint max_width = 0;
	gint i;

	texts[0] = _("No match");
	texts[1] = "9999/9999";
	layout = gtk_widget_create_pango_layout(label, NULL);
	for (i = 0; i < 2; i++) {
		pango_layout_set_text(layout, texts[i], -1);
		pango_layout_get_pixel_size(layout, &width, NULL);
		max_width = MAX(max_width, width);
	}
	g_object_unref(layout);
	gtk_widget_set_size_request(label, max_width, -1);
}

/* Tint the search entry when the search has matches (active TRUE), or
   remove the tint (active FALSE), as the quick search does. */
static void prefs_filtering_search_set_tint(gboolean active)
{
	if (active)
		gtkut_widget_set_colors(filtering.search_entry,
				&prefs_common.color[COL_FILTERING_SEARCH_ACTIVE_BG],
				&prefs_common.color[COL_FILTERING_SEARCH_ACTIVE]);
	else
		gtkut_widget_set_colors(filtering.search_entry, NULL, NULL);
}

/* Tint the search entry for an invalid regular expression. */
static void prefs_filtering_search_set_error_tint(void)
{
	gtkut_widget_set_colors(filtering.search_entry,
			&prefs_common.color[COL_FILTERING_SEARCH_ERROR_BG],
			&prefs_common.color[COL_FILTERING_SEARCH_ERROR]);
}

/* Show a warning icon, explained by its tooltip, in place of the search icon
   of the entry for an invalid regular expression (error TRUE), or put the
   search icon back (error FALSE). */
static void prefs_filtering_search_set_error_icon(gboolean error)
{
	GtkEntry *entry = GTK_ENTRY(filtering.search_entry);

	gtk_entry_set_icon_from_icon_name(entry, GTK_ENTRY_ICON_PRIMARY,
			error ? "dialog-warning-symbolic" : "edit-find-symbolic");
	gtk_entry_set_icon_tooltip_text(entry, GTK_ENTRY_ICON_PRIMARY,
			error ? _("Invalid regular expression") : NULL);
}

/* Count the matching rules and locate the selected one among them, then show
   that as "i/total" (or "No match"), tint the entry when something matches,
   and enable the prev/next buttons when they can move to another match.
   Called after every search move, so the feedback always describes what the
   list is currently showing. */
static void prefs_filtering_search_update_feedback(void)
{
	GtkTreeView *list_view = GTK_TREE_VIEW(filtering.cond_list_view);
	GtkTreeModel *model = gtk_tree_view_get_model(list_view);
	const gchar *key;
	gchar *text;
	gint scope;
	gint n_rows;
	gint total = 0;
	gint index = 0;
	gint sel;
	gint i;
	GtkTreeIter iter;
	PrefsFilteringSearch search;
	gboolean valid;

	key = gtk_entry_get_text(GTK_ENTRY(filtering.search_entry));

	if (key == NULL || *key == '\0') {
		gtk_label_set_text(GTK_LABEL(filtering.search_count_label), "");
		prefs_filtering_search_set_tint(FALSE);
		prefs_filtering_search_set_error_icon(FALSE);
		gtk_widget_set_sensitive(filtering.search_prev_btn, FALSE);
		gtk_widget_set_sensitive(filtering.search_next_btn, FALSE);
		return;
	}

	scope = gtk_combo_box_get_active(GTK_COMBO_BOX(filtering.search_scope_combo));
	if (scope < 0)
		scope = PREFS_FILTERING_SEARCH_ANY;

	sel = gtkut_list_view_get_single_selected_row(list_view);
	n_rows = gtk_tree_model_iter_n_children(model, NULL);

	prefs_filtering_search_init(&search, key);
	for (i = 0; i < n_rows; i++) {
		if (!gtk_tree_model_iter_nth_child(model, &iter, NULL, i))
			continue;
		if (!prefs_filtering_search_row_match(model, &iter, scope, &search))
			continue;
		total++;
		if (i == sel)
			index = total;
	}
	valid = search.valid;
	prefs_filtering_search_clear(&search);

	prefs_filtering_search_set_error_icon(!valid);
	if (!valid) {
		gtk_label_set_text(GTK_LABEL(filtering.search_count_label), "");
		prefs_filtering_search_set_error_tint();
	} else if (total == 0) {
		gtk_label_set_text(GTK_LABEL(filtering.search_count_label), _("No match"));
		prefs_filtering_search_set_tint(FALSE);
	} else {
		text = g_strdup_printf("%d/%d", index, total);
		gtk_label_set_text(GTK_LABEL(filtering.search_count_label), text);
		g_free(text);
		prefs_filtering_search_set_tint(TRUE);
	}

	/* moving is pointless when the only match is already the selected row */
	gtk_widget_set_sensitive(filtering.search_prev_btn,
				 total > 1 || (total == 1 && index == 0));
	gtk_widget_set_sensitive(filtering.search_next_btn,
				 total > 1 || (total == 1 && index == 0));
}

static void prefs_filtering_search_prev_btn_cb(GtkButton *button, gpointer data)
{
	prefs_filtering_search_move(FALSE, FALSE);
}

static void prefs_filtering_search_next_btn_cb(GtkButton *button, gpointer data)
{
	prefs_filtering_search_move(TRUE, FALSE);
}

static void prefs_filtering_search_combo_add(GtkListStore *store,
					     const gchar *text, gint action,
					     gboolean has_check, gboolean checked)
{
	GtkTreeIter iter;

	gtk_list_store_append(store, &iter);
	gtk_list_store_set(store, &iter,
			   SEARCH_COMBO_TEXT, text,
			   SEARCH_COMBO_ACTION, action,
			   SEARCH_COMBO_HAS_CHECK, has_check,
			   SEARCH_COMBO_CHECKED, checked,
			   -1);
}

static gboolean prefs_filtering_search_combo_separator(GtkTreeModel *model,
						       GtkTreeIter *iter,
						       gpointer data)
{
	gint action;

	gtk_tree_model_get(model, iter, SEARCH_COMBO_ACTION, &action, -1);
	return action == PREFS_FILTERING_SEARCH_SEPARATOR;
}

/* Scopes (the chosen one is shown while closed), then the options as
   check entries, as in the quick search. */
static GtkWidget *prefs_filtering_search_combo_create(void)
{
	GtkListStore *store;
	GtkWidget *combo;
	GtkCellRenderer *renderer;

	store = gtk_list_store_new(N_SEARCH_COMBO_COLUMNS, G_TYPE_STRING,
				   G_TYPE_INT, G_TYPE_BOOLEAN, G_TYPE_BOOLEAN);
	prefs_filtering_search_combo_add(store, _("Any"),
			PREFS_FILTERING_SEARCH_ANY, FALSE, FALSE);
	prefs_filtering_search_combo_add(store, _("Name"),
			PREFS_FILTERING_SEARCH_NAME, FALSE, FALSE);
	prefs_filtering_search_combo_add(store, _("Account"),
			PREFS_FILTERING_SEARCH_ACCOUNT, FALSE, FALSE);
	prefs_filtering_search_combo_add(store, _("Rule"),
			PREFS_FILTERING_SEARCH_RULE, FALSE, FALSE);
	prefs_filtering_search_combo_add(store, NULL,
			PREFS_FILTERING_SEARCH_SEPARATOR, FALSE, FALSE);
	prefs_filtering_search_combo_add(store, _("Case sensitive"),
			PREFS_FILTERING_SEARCH_CASE, TRUE,
			prefs_common.filtering_search_case);
	prefs_filtering_search_combo_add(store, _("Regular expression"),
			PREFS_FILTERING_SEARCH_REGEXP, TRUE,
			prefs_common.filtering_search_regexp);
	prefs_filtering_search_combo_add(store, _("Whole word match"),
			PREFS_FILTERING_SEARCH_WORD, TRUE,
			prefs_common.filtering_search_word);
	prefs_filtering_search_combo_add(store, NULL,
			PREFS_FILTERING_SEARCH_SEPARATOR, FALSE, FALSE);
	prefs_filtering_search_combo_add(store, _("Remember search"),
			PREFS_FILTERING_SEARCH_REMEMBER, TRUE,
			prefs_common.filtering_search_remember);

	combo = gtk_combo_box_new_with_model(GTK_TREE_MODEL(store));
	g_object_unref(store);
	gtk_combo_box_set_row_separator_func(GTK_COMBO_BOX(combo),
			prefs_filtering_search_combo_separator, NULL, NULL);
	/* as in the quick search: the focus stays in the search entry */
	gtk_widget_set_focus_on_click(combo, FALSE);

	renderer = gtk_cell_renderer_toggle_new();
	gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(combo), renderer, FALSE);
	gtk_cell_layout_set_attributes(GTK_CELL_LAYOUT(combo), renderer,
			"visible", SEARCH_COMBO_HAS_CHECK,
			"active", SEARCH_COMBO_CHECKED,
			NULL);
	renderer = gtk_cell_renderer_text_new();
	gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(combo), renderer, TRUE);
	gtk_cell_layout_set_attributes(GTK_CELL_LAYOUT(combo), renderer,
			"text", SEARCH_COMBO_TEXT, NULL);

	/* the scope and the options are kept across restarts */
	if (prefs_common.filtering_search_scope < PREFS_FILTERING_SEARCH_ANY
	    || prefs_common.filtering_search_scope > PREFS_FILTERING_SEARCH_RULE)
		prefs_common.filtering_search_scope = PREFS_FILTERING_SEARCH_ANY;
	gtk_combo_box_set_active(GTK_COMBO_BOX(combo),
				 prefs_common.filtering_search_scope);
	gtk_widget_show(combo);

	return combo;
}

/* Toggle the option of a check entry: its preference and its mark. */
static void prefs_filtering_search_option_toggle(GtkTreeModel *model,
						 GtkTreeIter *iter, gint action)
{
	gboolean *pref = NULL;

	switch (action) {
	case PREFS_FILTERING_SEARCH_REMEMBER:
		pref = &prefs_common.filtering_search_remember;
		break;
	case PREFS_FILTERING_SEARCH_CASE:
		pref = &prefs_common.filtering_search_case;
		break;
	case PREFS_FILTERING_SEARCH_REGEXP:
		pref = &prefs_common.filtering_search_regexp;
		break;
	case PREFS_FILTERING_SEARCH_WORD:
		pref = &prefs_common.filtering_search_word;
		break;
	default:
		return;
	}

	*pref = !*pref;
	gtk_list_store_set(GTK_LIST_STORE(model), iter,
			   SEARCH_COMBO_CHECKED, *pref, -1);
}

static void prefs_filtering_search_scope_cb(GtkComboBox *combo, gpointer data)
{
	GtkTreeModel *model = gtk_combo_box_get_model(combo);
	GtkTreeIter iter;
	gboolean has_check;
	gint action;

	if (!gtk_combo_box_get_active_iter(combo, &iter))
		return;
	gtk_tree_model_get(model, &iter,
			   SEARCH_COMBO_ACTION, &action,
			   SEARCH_COMBO_HAS_CHECK, &has_check,
			   -1);

	if (!has_check) {
		prefs_common.filtering_search_scope = action;
		prefs_filtering_search_move(TRUE, TRUE);
		gtk_widget_grab_focus(filtering.search_entry);
		return;
	}

	prefs_filtering_search_option_toggle(model, &iter, action);
	gtk_widget_grab_focus(filtering.search_entry);

	/* show the scope again, quietly */
	g_signal_handlers_block_by_func(G_OBJECT(combo),
			G_CALLBACK(prefs_filtering_search_scope_cb), data);
	gtk_combo_box_set_active(combo, prefs_common.filtering_search_scope);
	g_signal_handlers_unblock_by_func(G_OBJECT(combo),
			G_CALLBACK(prefs_filtering_search_scope_cb), data);

	/* the match options change the matches */
	if (action != PREFS_FILTERING_SEARCH_REMEMBER)
		prefs_filtering_search_move(TRUE, TRUE);
}

static gboolean prefs_filtering_list_key_pressed(GtkWidget *widget, GdkEventKey *event,
						gpointer data)
{
	guint32 uc;

	/* a printable keystroke on the rules list starts a search in the search
	 * bar (replaces the former GtkTreeView type-ahead, which was Name-only
	 * and prefix-only): grab the bar and forward the key so it lands there */
	if (event && (event->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK)) == 0) {
		uc = gdk_keyval_to_unicode(event->keyval);
		if (uc != 0 && g_unichar_isgraph(uc)
				&& !gtk_widget_has_focus(filtering.search_entry)) {
			gtk_widget_grab_focus(filtering.search_entry);
			gtk_editable_set_position(GTK_EDITABLE(filtering.search_entry), -1);
			gtk_widget_event(filtering.search_entry, (GdkEvent *) event);
			return TRUE;
		}
	}

	return FALSE;
}

static void prefs_filtering_set_list(void)
{
	gint row = 1;
	FilteringProp *prop;
	GSList * cur;
	gchar * filtering_str;
	GSList * prefs_filtering;

        prefs_filtering = *p_processing_list;
	for (cur = prefs_filtering ; cur != NULL ; cur = g_slist_next(cur))
		filteringprop_free((FilteringProp *) cur->data);
	g_slist_free(prefs_filtering);
	prefs_filtering = NULL;
	

	while (NULL != (filtering_str = prefs_filtering_list_view_get_rule
						(filtering.cond_list_view, row))) {
		/* FIXME: this strcmp() is bogus: "(New)" should never
		 * be inserted in the storage */
		if (strcmp(filtering_str, _("(New)")) != 0) {
			gboolean enabled;
			gchar *name;
			gint account_id = 0;

			prefs_filtering_list_view_get_rule_info(
					filtering.cond_list_view, row,
					&enabled, &name, &account_id);
			prop = matcher_parser_get_filtering(filtering_str);
			if (prop) {
				prop->enabled = enabled;
				if (prop->name != NULL)
					g_free(prop->name);
				prop->name = name;
				prop->account_id = account_id;
				prefs_filtering = 
					g_slist_append(prefs_filtering, prop);
			}
		}

		g_free(filtering_str);
		row++;
	}				
	
        *p_processing_list = prefs_filtering;
}

static gint prefs_filtering_list_view_set_row(gint row, FilteringProp * prop)
{
	GtkTreeView *list_view = GTK_TREE_VIEW(filtering.cond_list_view);
	gchar *str = NULL;
	GtkListStore *list_store;
	gchar *name = NULL;
	gint account_id = 0;
	gchar *account_name = (gchar *)C_("Filtering Account Menu", "All");
	gboolean enabled = TRUE;

	if (prop)
		str = filteringprop_to_string(prop);
	if (str == NULL)
		return -1;

	if (prop) {
		if (prop->name)
			name = prop->name;
		account_id = prop->account_id;
		if (account_id > 0)
			account_name = account_find_from_id(account_id)->account_name;
		enabled = prop->enabled;
	}

	list_store = GTK_LIST_STORE(gtk_tree_view_get_model(list_view));

	row = prefs_filtering_list_view_insert_rule(list_store, row,
						    enabled,
						    name,
						    account_id,
							account_name,
						    str,
						    prop != NULL);

	g_free(str);

	return row;
}

static void prefs_filtering_condition_define_done(MatcherList * matchers)
{
	gchar * str;

	if (matchers == NULL)
		return;

	str = matcherlist_to_string(matchers);

	if (str != NULL) {
		gtk_entry_set_text(GTK_ENTRY(filtering.cond_entry), str);
		g_free(str);
	}
}

static void prefs_filtering_condition_define(gpointer action, gpointer data)
{
	gchar * cond_str;
	MatcherList * matchers = NULL;

	cond_str = gtk_editable_get_chars(GTK_EDITABLE(filtering.cond_entry), 0, -1);

	if (*cond_str != '\0') {
		matchers = matcher_parser_get_cond(cond_str, NULL);
		if (matchers == NULL)
			alertpanel_error(_("Condition string is not valid."));
	}
	
	g_free(cond_str);

	prefs_matcher_open(matchers, prefs_filtering_condition_define_done);

	if (matchers != NULL)
		matcherlist_free(matchers);
}

static void prefs_filtering_action_define_done(GSList * action_list)
{
	gchar * str;

	if (action_list == NULL)
		return;

	str = filteringaction_list_to_string(action_list);

	if (str != NULL) {
		gtk_entry_set_text(GTK_ENTRY(filtering.action_entry), str);
		g_free(str);
	}
}

static void prefs_filtering_action_define(gpointer action, gpointer data)
{
	gchar * action_str;
	GSList * action_list = NULL;

	action_str = gtk_editable_get_chars(GTK_EDITABLE(filtering.action_entry), 0, -1);

	if (*action_str != '\0') {
		action_list = matcher_parser_get_action_list(action_str);
		if (action_list == NULL)
			alertpanel_error(_("Action string is not valid."));
	}
	
	g_free(action_str);

	prefs_filtering_action_open(action_list,
            prefs_filtering_action_define_done);

	if (action_list != NULL) {
                GSList * cur;
		for(cur = action_list ; cur != NULL ; cur = cur->next) {
                        filteringaction_free(cur->data);
                }
        }
}


/* register / substitute delete buttons */


static FilteringProp * prefs_filtering_dialog_to_filtering(gboolean alert)
{
	MatcherList * cond;
	gboolean enabled = TRUE;
	gchar * name = NULL;
	gint account_id = 0;
	gchar * cond_str = NULL;
	gchar * action_str = NULL;
	FilteringProp * prop = NULL;
	GSList * action_list;

	name = gtk_editable_get_chars(GTK_EDITABLE(filtering.name_entry), 0, -1);
	
	account_id = combobox_get_active_data(GTK_COMBO_BOX(filtering.account_combobox));

	cond_str = gtk_editable_get_chars(GTK_EDITABLE(filtering.cond_entry), 0, -1);
	if (*cond_str == '\0') {
		if(alert == TRUE) alertpanel_error(_("Condition string is empty."));
		goto fail;
	}
	
	action_str = gtk_editable_get_chars(GTK_EDITABLE(filtering.action_entry), 0, -1);
	if (*action_str == '\0') {
		if(alert == TRUE) alertpanel_error(_("Action string is empty."));
		goto fail;
	}

	cond = matcher_parser_get_cond(cond_str, NULL);

	if (cond == NULL) {
		if(alert == TRUE) alertpanel_error(_("Condition string is not valid."));
		goto fail;
	}
        
        action_list = matcher_parser_get_action_list(action_str);
	

	if (action_list == NULL) {
		if(alert == TRUE) alertpanel_error(_("Action string is not valid."));
		goto fail;
	}

	prop = filteringprop_new(enabled, name, account_id, cond, action_list);

fail:
	g_free(name);
	g_free(cond_str);
	g_free(action_str);
	return prop;
}

static void prefs_filtering_register_cb(gpointer action, gpointer data)
{
	FilteringProp *prop;
	
	prop = prefs_filtering_dialog_to_filtering(TRUE);
	if (prop == NULL)
		return;
	prefs_filtering_list_view_set_row(-1, prop);
	
	filteringprop_free(prop);

	prefs_filtering_reset_dialog();
	modified = TRUE;
}

static void prefs_filtering_substitute_cb(gpointer action, gpointer data)
{
	gint selected_row = gtkut_list_view_get_single_selected_row
		(GTK_TREE_VIEW(filtering.cond_list_view));
	FilteringProp *prop;
	gboolean enabled;
	gchar *name;
	gint account_id;
	
	if (selected_row <= 0)
		return;

	prop = prefs_filtering_dialog_to_filtering(TRUE);

	if (prop == NULL) 
		return;

	/* prop->emabled is always TRUE here, re-use the value from the selected row 
	   as we don't substitute this value from dialog */
	prefs_filtering_list_view_get_rule_info(
			filtering.cond_list_view, selected_row,
			&enabled, &name, &account_id);
	g_free(name); /* We're not using this. */
	prop->enabled = enabled;

	prefs_filtering_list_view_set_row(selected_row, prop);

	filteringprop_free(prop);

	prefs_filtering_row_selected(gtk_tree_view_get_selection(
				GTK_TREE_VIEW(filtering.cond_list_view)),
				GTK_TREE_VIEW(filtering.cond_list_view));
	modified = TRUE;
}

static void prefs_filtering_set_enabled(gboolean enabled)
{
	GtkTreeView *list_view = GTK_TREE_VIEW(filtering.cond_list_view);
	GtkTreeModel *model = gtk_tree_view_get_model(list_view);
	gint *sel;
	gint k, i;

	sel = gtkut_list_view_get_selected_rows(list_view, &k);
	if (sel == NULL)
		return;

	for (i = 0; i < k; i++) {
		GtkTreeIter iter;

		if (gtk_tree_model_iter_nth_child(model, &iter, NULL, sel[i]))
			gtk_list_store_set(GTK_LIST_STORE(model), &iter,
					   PREFS_FILTERING_ENABLED, enabled, -1);
	}

	g_free(sel);
	modified = TRUE;
}

static void prefs_filtering_enable_cb(gpointer action, gpointer data)
{
	prefs_filtering_set_enabled(TRUE);
}

static void prefs_filtering_disable_cb(gpointer action, gpointer data)
{
	prefs_filtering_set_enabled(FALSE);
}

static void prefs_filtering_clip_source_reset(void)
{
	clip_source_global = NULL;
	g_free(clip_source_id);
	clip_source_id = NULL;
}

/* find the identifier of the folder whose processing list is *plist (walking
   the folder tree and comparing the list address); returns NULL when plist is
   not a folder processing list. Caller frees. */
static gboolean prefs_filtering_find_plist_func(GNode *node, gpointer data)
{
	gpointer *d = data;
	GSList **target = (GSList **)d[0];
	FolderItem *item = node->data;

	if (item != NULL && item->prefs != NULL
			&& &item->prefs->processing == target) {
		d[1] = folder_item_get_identifier(item);
		return TRUE;   /* stop the traversal */
	}
	return FALSE;
}

static gchar *prefs_filtering_source_folder_id(GSList **plist)
{
	GList *cur;
	gpointer d[2];

	d[0] = plist;
	d[1] = NULL;
	for (cur = folder_get_list(); cur != NULL && d[1] == NULL;
			cur = g_list_next(cur)) {
		Folder *folder = (Folder *)cur->data;

		g_node_traverse(folder->node, G_PRE_ORDER, G_TRAVERSE_ALL, -1,
				prefs_filtering_find_plist_func, d);
	}
	return (gchar *)d[1];
}

/* two rules are considered the same when their serialized form, name, account
   and enabled flag all match (a complete identity, used to find the buffered
   rules back in their source list at commit time) */
static gboolean prefs_filtering_prop_equal(FilteringProp *a, FilteringProp *b)
{
	gchar *sa, *sb;
	gboolean eq;

	if (a->account_id != b->account_id || a->enabled != b->enabled)
		return FALSE;
	if ((a->name == NULL) != (b->name == NULL))
		return FALSE;
	if (a->name != NULL && strcmp(a->name, b->name) != 0)
		return FALSE;

	sa = filteringprop_to_string(a);
	sb = filteringprop_to_string(b);
	eq = (sa != NULL && sb != NULL && strcmp(sa, sb) == 0);
	g_free(sa);
	g_free(sb);
	return eq;
}

/*!
 *\brief	Commit a deferred cut: remove the buffered rules from their source
 *		list.
 *
 *		Called from prefs_filtering_ok() after the target list has been
 *		stored and before the config is written, so the source removal is
 *		persisted in the same transaction (prefs_matcher_write_config()
 *		serializes every global and per-folder list from memory). After a
 *		successful move the buffer becomes a plain copy, so a further paste
 *		no longer moves.
 */
static void prefs_filtering_commit_cut(void)
{
	GSList **src = NULL;
	GSList *cur;

	if (!pending_cut_commit || !clip_is_cut)
		return;

	/* resolve the source list now: globals by their (never-freed) address, a
	   folder by re-resolving its identifier. If the folder no longer exists
	   (deleted by any path since the cut), src stays NULL and the move simply
	   degrades to a copy -- a freed list is never dereferenced. */
	if (clip_source_global != NULL) {
		src = clip_source_global;
	} else if (clip_source_id != NULL) {
		FolderItem *item = folder_find_item_from_identifier(clip_source_id);

		if (item != NULL && item->prefs != NULL)
			src = &item->prefs->processing;
	}

	if (src != NULL) {
		for (cur = filtering_clip.items; cur != NULL; cur = cur->next) {
			FilteringProp *want = (FilteringProp *)cur->data;
			GSList *s;

			for (s = *src; s != NULL; s = s->next) {
				FilteringProp *have = (FilteringProp *)s->data;

				if (prefs_filtering_prop_equal(want, have)) {
					*src = g_slist_remove(*src, have);
					filteringprop_free(have);
					break;
				}
			}
		}
	}

	clip_is_cut = FALSE;
	pending_cut_commit = FALSE;
}

/*!
 *\brief	Copy the selected rules into the session clipboard.
 *
 *		Each selected rule is rebuilt from its stored string (name,
 *		account and enabled flag preserved) and deep-copied into a new
 *		clipboard, replacing any previous content. The "(New)" row is
 *		never copied. Nothing is copied (the previous clipboard is kept)
 *		when no rule row is selected.
 */
static gboolean prefs_filtering_copy_to_clip(GtkTreeView *list_view)
{
	GSList *newclip = NULL;
	gint *sel;
	gint k, i;

	sel = gtkut_list_view_get_selected_rows(list_view, &k);
	if (sel == NULL)
		return FALSE;

	for (i = 0; i < k; i++) {
		FilteringProp *prop;
		gchar *rule_str;
		gchar *name = NULL;
		gboolean enabled = TRUE;
		gint account_id = 0;

		rule_str = prefs_filtering_list_view_get_rule(GTK_WIDGET(list_view),
				sel[i]);
		if (rule_str == NULL)
			continue;
		prefs_filtering_list_view_get_rule_info(GTK_WIDGET(list_view),
				sel[i], &enabled, &name, &account_id);
		prop = matcher_parser_get_filtering(rule_str);
		if (prop != NULL) {
			if (prop->name != NULL)
				g_free(prop->name);
			prop->name = g_strdup(name);
			prop->account_id = account_id;
			prop->enabled = enabled;
			newclip = g_slist_append(newclip, prop);
		}
		g_free(name);
		g_free(rule_str);
	}

	g_free(sel);

	if (newclip == NULL)
		return FALSE;

	gtkut_list_clip_set(&filtering_clip, newclip);
	prefs_filtering_clip_source_reset();
	pending_cut_commit = FALSE;   /* a new copy/cut abandons any pending move */
	return TRUE;
}

static void prefs_filtering_copy_cb(gpointer action, gpointer data)
{
	if (prefs_filtering_copy_to_clip(GTK_TREE_VIEW(filtering.cond_list_view)))
		clip_is_cut = FALSE;   /* source already reset by copy_to_clip */
}

static void prefs_filtering_cut_cb(gpointer action, gpointer data)
{
	/* deferred, transactional cut: only buffer the rules and remember the
	   source (a global by address, a folder by identifier); nothing is removed
	   now -- the source rows are removed and re-serialized only when the target
	   dialog is closed with OK (see prefs_filtering_commit_cut()), so a
	   cancel/quit/crash never loses data */
	if (prefs_filtering_copy_to_clip(GTK_TREE_VIEW(filtering.cond_list_view))) {
		clip_is_cut = TRUE;
		if (p_processing_list == &filtering_rules
				|| p_processing_list == &pre_global_processing
				|| p_processing_list == &post_global_processing)
			clip_source_global = p_processing_list;
		else
			clip_source_id = prefs_filtering_source_folder_id(p_processing_list);
	}
}

static void prefs_filtering_paste_cb(gpointer action, gpointer data)
{
	GtkTreeView *list_view = GTK_TREE_VIEW(filtering.cond_list_view);
	GSList *cur;
	gint pos, i;

	if (filtering_clip.items == NULL)
		return;

	/* insert after the last selected rule, or append at the end */
	pos = gtkut_list_view_get_paste_row(list_view);

	i = 0;
	for (cur = filtering_clip.items; cur != NULL; cur = cur->next) {
		FilteringProp *src = (FilteringProp *)cur->data;
		FilteringProp *copy = filteringprop_copy(src);

		/* filteringprop_copy() does not carry account_id; keep it only when
		   the target context is per-account AND that account still exists
		   (it may have been deleted since the copy/cut), otherwise reset to
		   "All" -- this also avoids a NULL deref in set_row on a stale id */
		if (cur_per_account && src->account_id > 0
				&& account_find_from_id(src->account_id) != NULL)
			copy->account_id = src->account_id;
		else
			copy->account_id = 0;
		prefs_filtering_list_view_set_row(-(pos + i) - 2, copy);
		filteringprop_free(copy);
		i++;
	}

	/* select the pasted rules */
	gtkut_list_view_select_rows(list_view, pos + 1,
				    g_slist_length(filtering_clip.items));

	/* a paste of a cut arms the move: the source rules will be removed when
	   this (target) dialog is closed with OK */
	if (clip_is_cut)
		pending_cut_commit = TRUE;

	modified = TRUE;
}

static void prefs_filtering_delete_cb(gpointer action, gpointer data)
{
	GtkTreeView *list_view = GTK_TREE_VIEW(filtering.cond_list_view);
	GtkTreeModel *model = gtk_tree_view_get_model(list_view);
	GList *iters = NULL, *cur;
	gint *sel;
	gint k, i;

	sel = gtkut_list_view_get_selected_rows(list_view, &k);
	if (sel == NULL)
		return;

	if (alertpanel(_("Delete rule"),
		       k > 1 ? _("Do you really want to delete the selected rules?")
			     : _("Do you really want to delete this rule?"),
		       NULL, _("_Cancel"), "edit-delete", _("D_elete"), NULL, NULL,
		       ALERTFOCUS_SECOND) == G_ALERTDEFAULT) {
		g_free(sel);
		return;
	}

	/* grab iterators first (a list store keeps them valid across removals),
	   so shifting row numbers do not matter while deleting */
	for (i = 0; i < k; i++) {
		GtkTreeIter *iter = g_new(GtkTreeIter, 1);

		if (gtk_tree_model_iter_nth_child(model, iter, NULL, sel[i]))
			iters = g_list_prepend(iters, iter);
		else
			g_free(iter);
	}
	for (cur = iters; cur != NULL; cur = cur->next)
		gtk_list_store_remove(GTK_LIST_STORE(model), (GtkTreeIter *)cur->data);
	g_list_free_full(iters, g_free);

	g_free(sel);
	prefs_filtering_reset_dialog();
	modified = TRUE;
}

static void prefs_filtering_delete_all_cb(gpointer action, gpointer data)
{
	GtkListStore *list_store;
	
	if (alertpanel(_("Delete all rules"),
		       _("Do you really want to delete all the rules?"),
		       NULL, _("_Cancel"), "edit-delete", _("D_elete"), NULL, NULL,
		       ALERTFOCUS_SECOND) == G_ALERTDEFAULT)
		return;

	list_store = GTK_LIST_STORE(gtk_tree_view_get_model(GTK_TREE_VIEW(filtering.cond_list_view)));
	prefs_filtering_clear_list(list_store);

	prefs_filtering_reset_dialog();
	modified = TRUE;
}

static void prefs_filtering_clear_cb(gpointer action, gpointer data)
{
	prefs_filtering_reset_dialog();
}

static void prefs_filtering_duplicate_cb(gpointer action, gpointer data)
{
	GtkTreeView *list_view = GTK_TREE_VIEW(filtering.cond_list_view);
	gint *sel;
	gint k, i;

	sel = gtkut_list_view_get_selected_rows(list_view, &k);
	if (sel == NULL)
		return;

	/* insert the copies from the bottom up so the not-yet-processed row
	   numbers stay valid as rows are inserted */
	for (i = k - 1; i >= 0; i--) {
		FilteringProp *prop;
		gchar *rule_str;
		gchar *name = NULL;
		gboolean enabled = TRUE;
		gint account_id = 0;

		rule_str = prefs_filtering_list_view_get_rule(GTK_WIDGET(list_view),
				sel[i]);
		if (rule_str == NULL)
			continue;

		prefs_filtering_list_view_get_rule_info(GTK_WIDGET(list_view),
				sel[i], &enabled, &name, &account_id);

		prop = matcher_parser_get_filtering(rule_str);
		if (prop != NULL) {
			if (prop->name != NULL)
				g_free(prop->name);
			prop->name = g_strdup(name);
			prop->account_id = account_id;
			prop->enabled = enabled;
			prefs_filtering_list_view_set_row(-sel[i]-2, prop);
			filteringprop_free(prop);
		}
		g_free(name);
		g_free(rule_str);
	}

	g_free(sel);
	prefs_filtering_reset_dialog();
	modified = TRUE;
}

static void prefs_filtering_move_selected(GtkutListMove move)
{
	if (gtkut_list_view_move_selected_rows(
			GTK_TREE_VIEW(filtering.cond_list_view), move))
		modified = TRUE;
}

static void prefs_filtering_top(gpointer action, gpointer data)
{
	prefs_filtering_move_selected(GTKUT_LIST_MOVE_TOP);
}

static void prefs_filtering_page_up(gpointer action, gpointer data)
{
	prefs_filtering_move_selected(GTKUT_LIST_MOVE_PAGE_UP);
}

static void prefs_filtering_up(gpointer action, gpointer data)
{
	prefs_filtering_move_selected(GTKUT_LIST_MOVE_UP);
}

static void prefs_filtering_down(gpointer action, gpointer data)
{
	prefs_filtering_move_selected(GTKUT_LIST_MOVE_DOWN);
}

static void prefs_filtering_page_down(gpointer action, gpointer data)
{
	prefs_filtering_move_selected(GTKUT_LIST_MOVE_PAGE_DOWN);
}

static void prefs_filtering_bottom(gpointer action, gpointer data)
{
	prefs_filtering_move_selected(GTKUT_LIST_MOVE_BOTTOM);
}

static void prefs_filtering_select_set(FilteringProp *prop)
{
	gchar *matcher_str;
        gchar *action_str;

	prefs_filtering_reset_dialog();

	matcher_str = matcherlist_to_string(prop->matchers);
	if (matcher_str == NULL) {
		return;
	}
	
	if (prop->name != NULL)
		gtk_entry_set_text(GTK_ENTRY(filtering.name_entry), prop->name);

	combobox_select_by_data(GTK_COMBO_BOX(filtering.account_combobox), prop->account_id);
		
	gtk_entry_set_text(GTK_ENTRY(filtering.cond_entry), matcher_str);

        action_str = filteringaction_list_to_string(prop->action_list);
	if (action_str != NULL)
		gtk_entry_set_text(GTK_ENTRY(filtering.action_entry), action_str);

	g_free(action_str);
	g_free(matcher_str);
}

static gint prefs_filtering_deleted(GtkWidget *widget, GdkEventAny *event,
				 gpointer data)
{
	prefs_filtering_cancel(NULL, NULL);
	return TRUE;
}

static gboolean prefs_filtering_key_pressed(GtkWidget *widget, GdkEventKey *event,
				     gpointer data)
{
	if (event == NULL)
		return FALSE;

	if (event->keyval == GDK_KEY_Escape) {
		prefs_filtering_cancel(NULL, NULL);
		return TRUE;
	}

	/* Ctrl+C/X/V act on the rules list (its own internal buffer) only when
	   the list has the focus; text fields keep their normal system-clipboard
	   copy/cut/paste, so the two clipboards never interfere */
	switch (gtkut_list_view_get_clip_key(
			GTK_TREE_VIEW(filtering.cond_list_view), event)) {
	case GTKUT_LIST_CLIP_COPY:
		prefs_filtering_copy_cb(NULL, NULL);
		return TRUE;
	case GTKUT_LIST_CLIP_CUT:
		prefs_filtering_cut_cb(NULL, NULL);
		return TRUE;
	case GTKUT_LIST_CLIP_PASTE:
		prefs_filtering_paste_cb(NULL, NULL);
		return TRUE;
	default:
		break;
	}

	return FALSE;
}

static gboolean prefs_filtering_check_mod(gboolean check_changed_list)
{
	FilteringProp * prop;
	gchar * str;
	gchar * filtering_str;
	gint row = 1;
	AlertValue val;
	
	prop = prefs_filtering_dialog_to_filtering(FALSE);
	
	if (check_changed_list) {
		if (modified && alertpanel(_("Filtering rules not saved"),
					 _("The list of filtering rules have been modified. Close anyway?"),
					 "window-close", _("_Close"), NULL, _("_Continue editing"),
					 NULL, NULL, ALERTFOCUS_SECOND) != G_ALERTDEFAULT) {
			if (prop != NULL)
				filteringprop_free(prop);
			return TRUE;
		}
	}
	
	/* check if a rule is being edited */
	if (prop != NULL) {
		str = filteringprop_to_string(prop);

		while (NULL != (filtering_str = (prefs_filtering_list_view_get_rule
							(filtering.cond_list_view,
							 row)))) {
			if (strcmp(filtering_str, str) == 0)
				break;
			row++;
			g_free(filtering_str);
		}	

		if (!filtering_str) {
			val = alertpanel(_("Entry not saved"),
				 _("The entry was not saved. Close anyway?"),
				 "window-close", _("_Close"), NULL, _("_Continue editing"),
				 NULL, NULL, ALERTFOCUS_SECOND);
			if (G_ALERTDEFAULT != val) {
				g_free(filtering_str);
				g_free(str); /* fixed two leaks: huzzah! */
				filteringprop_free(prop);
				return TRUE;
			}
		}		

		g_free(filtering_str);
		g_free(str);
		filteringprop_free(prop); /* fixed a leak: huzzah! */
	} else {
		gchar *name, *condition, *action;
		name = gtk_editable_get_chars(GTK_EDITABLE(filtering.name_entry), 0, -1);
		condition = gtk_editable_get_chars(GTK_EDITABLE(filtering.cond_entry), 0, -1);
		action = gtk_editable_get_chars(GTK_EDITABLE(filtering.action_entry), 0, -1);
		if (strlen(name) || 
		    strlen(condition) || 
		    strlen(action)) {
			val = alertpanel(_("Entry not saved"),
				 _("The entry was not saved. Close anyway?"),
				 "window-close", _("_Close"), NULL, _("_Continue editing"),
				 NULL, NULL, ALERTFOCUS_SECOND);
			if (G_ALERTDEFAULT != val) {
				g_free(name);
				g_free(condition);
				g_free(action);
				return TRUE;
			}
		}
		g_free(name);
		g_free(condition);
		g_free(action);
	}
	return FALSE;
}

static void prefs_filtering_ok(gpointer action, gpointer data)
{
	if (prefs_filtering_check_mod(FALSE))
		return;
	modified = FALSE;
	prefs_filtering_set_list();
	prefs_filtering_commit_cut();
	prefs_matcher_write_config();
	prefs_filtering_close();
}

static void prefs_filtering_cancel(gpointer action, gpointer data)
{
	if (prefs_filtering_check_mod(TRUE))
		return;
	modified = FALSE;
	pending_cut_commit = FALSE;   /* a cancelled paste never commits the cut */
	prefs_matcher_read_config();
	prefs_filtering_close();
}

static GtkListStore* prefs_filtering_create_data_store(void)
{
	return gtk_list_store_new(N_PREFS_FILTERING_COLUMNS,
				  G_TYPE_BOOLEAN,
				  G_TYPE_STRING,
				  G_TYPE_INT,
				  G_TYPE_STRING,
				  G_TYPE_STRING,
				  G_TYPE_BOOLEAN,
				 -1);
}

/*!
 *\brief	Insert filtering rule into store. Note that we access the
 *		tree view / store by index, which is a bit suboptimal, but
 *		at least it made GTK 2 porting easier.
 *
 *\param	list_store Store to operate on
 *\param	row -1 to add a new rule to store,
			row >=0 to change an existing row
			row <-1 insert a new row after (-row-2)
 *\param	enabled TRUE if rule is enabled
 *\param	name The Name of rule
 *\param	account_id The account ID
 *\param	account_name The account name or All or (New)
 *\param	rule String representation of rule
 *\param	prop TRUE if valid filtering rule; if FALSE it's the first
 *		entry in the store ("(New)").
 *
 *\return	int Row of inserted / changed rule.
 */
static gint prefs_filtering_list_view_insert_rule(GtkListStore *list_store,
						  gint row,
						  gboolean enabled,
						  const gchar *name,
						  gint account_id,
						  const gchar *account_name,
						  const gchar *rule,
						  gboolean prop) 
{
	GtkTreeIter iter;
	GtkTreeIter sibling;

	/* check if valid row at all */
	if (row >= 0) {
		if (!gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(list_store),
						   &iter, NULL, row))
			row = -1;
	} else if (row < -1) {
		if (!gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(list_store),
						   &sibling, NULL, -row-2))
			row = -1;						   
	}

	if (row == -1 ) {
		/* append new */
		gtk_list_store_append(list_store, &iter);
		gtk_list_store_set(list_store, &iter, 
				   PREFS_FILTERING_ENABLED, enabled,
				   PREFS_FILTERING_NAME, name,
				   PREFS_FILTERING_ACCOUNT_ID, account_id,
				   PREFS_FILTERING_ACCOUNT_NAME, account_name,
				   PREFS_FILTERING_RULE, rule,
				   PREFS_FILTERING_PROP, prop,
				   -1);
		return gtk_tree_model_iter_n_children(GTK_TREE_MODEL(list_store),
						      NULL) - 1;
	} else if (row < -1) {
		/* duplicate */
		gtk_list_store_insert_after(list_store, &iter, &sibling);
		gtk_list_store_set(list_store, &iter, 
				   PREFS_FILTERING_ENABLED, enabled,
				   PREFS_FILTERING_NAME, name,
				   PREFS_FILTERING_ACCOUNT_ID, account_id,
				   PREFS_FILTERING_ACCOUNT_NAME, account_name,
				   PREFS_FILTERING_RULE, rule,
				   PREFS_FILTERING_PROP, prop,
				   -1);
		return gtk_tree_model_iter_n_children(GTK_TREE_MODEL(list_store),
						      NULL) - 1;
	} else {
		/* change existing */
		gtk_list_store_set(list_store, &iter, 
				   PREFS_FILTERING_ENABLED, enabled,
				   PREFS_FILTERING_NAME, name,
				   PREFS_FILTERING_ACCOUNT_ID, account_id,
				   PREFS_FILTERING_ACCOUNT_NAME, account_name,
				   PREFS_FILTERING_RULE, rule,
				   -1);
		return row;				   
	}
}

/*!
 *\return	gchar * Rule at specified row - should be freed.
 */
static gchar *prefs_filtering_list_view_get_rule(GtkWidget *list, gint row)
{	
	GtkTreeView *list_view = GTK_TREE_VIEW(list);
	GtkTreeModel *model = gtk_tree_view_get_model(list_view);
	GtkTreeIter iter;
	gchar *result;

	if (!gtk_tree_model_iter_nth_child(model, &iter, NULL, row))
		return NULL;
	
	gtk_tree_model_get(model, &iter, 
			   PREFS_FILTERING_RULE, &result,
			   -1);
	
	return result;
}

static void prefs_filtering_list_view_get_rule_info(GtkWidget *list, gint row,
				gboolean *enabled, gchar **name, gint *account_id)
{	
	GtkTreeView *list_view = GTK_TREE_VIEW(list);
	GtkTreeModel *model = gtk_tree_view_get_model(list_view);
	GtkTreeIter iter;

	*enabled = TRUE;
	*name = NULL;

	if (gtk_tree_model_iter_nth_child(model, &iter, NULL, row)) {
		gtk_tree_model_get(model, &iter, 
				   PREFS_FILTERING_ENABLED, enabled,
				   PREFS_FILTERING_NAME, name,
				   PREFS_FILTERING_ACCOUNT_ID, account_id,
				   -1);
	}
}

static GtkActionGroup *prefs_filtering_popup_action = NULL;
static GtkWidget *prefs_filtering_popup_menu = NULL;

static GtkActionEntry prefs_filtering_popup_entries[] =
{
	{"PrefsFilteringPopup",			NULL, "PrefsFilteringPopup", NULL, NULL, NULL },
	{"PrefsFilteringPopup/Delete",		NULL, N_("_Delete"), NULL, NULL, G_CALLBACK(prefs_filtering_delete_cb) },
	{"PrefsFilteringPopup/DeleteAll",	NULL, N_("Delete _all"), NULL, NULL, G_CALLBACK(prefs_filtering_delete_all_cb) },
	{"PrefsFilteringPopup/Duplicate",	NULL, N_("D_uplicate"), NULL, NULL, G_CALLBACK(prefs_filtering_duplicate_cb) },
	{"PrefsFilteringPopup/Cut",		NULL, N_("Cu_t"), NULL, NULL, G_CALLBACK(prefs_filtering_cut_cb) },
	{"PrefsFilteringPopup/Copy",		NULL, N_("_Copy"), NULL, NULL, G_CALLBACK(prefs_filtering_copy_cb) },
	{"PrefsFilteringPopup/Paste",		NULL, N_("_Paste"), NULL, NULL, G_CALLBACK(prefs_filtering_paste_cb) },
	{"PrefsFilteringPopup/Enable",		NULL, N_("E_nable"), NULL, NULL, G_CALLBACK(prefs_filtering_enable_cb) },
	{"PrefsFilteringPopup/Disable",		NULL, N_("D_isable"), NULL, NULL, G_CALLBACK(prefs_filtering_disable_cb) },
#ifdef GENERIC_UMPC
	{"PrefsFilteringPopup/---",		NULL, "---", NULL, NULL, NULL },
	{"PrefsFilteringPopup/PageUp",		NULL, N_("Move one page up"), NULL, NULL, G_CALLBACK(prefs_filtering_page_up) },
	{"PrefsFilteringPopup/PageDown",	NULL, N_("Move one page down"), NULL, NULL, G_CALLBACK(prefs_filtering_page_down) },
#endif
};

static void prefs_filtering_row_selected(GtkTreeSelection *selection,
					 GtkTreeView *list_view)
{
	GtkTreeModel *model;
	GList *paths;
	gint *sel;
	gint k, count;
	gboolean multi;

	count = gtk_tree_selection_count_selected_rows(selection);
	multi = (count > 1);

	/* the edit-field area (Name/Account/Condition/Action grid + its Define
	   buttons) and the Add/Clear buttons are usable only while at most one
	   rule is selected (bulk mode disables editing); Replace additionally
	   needs exactly one existing rule (not the "(New)" row) */
	sel = gtkut_list_view_get_selected_rows(list_view, &k);
	gtk_widget_set_sensitive(filtering.edit_table, !multi);
	gtk_widget_set_sensitive(filtering.reg_btn, !multi);
	gtk_widget_set_sensitive(filtering.clear_btn, !multi);
	gtk_widget_set_sensitive(filtering.subst_btn, (sel != NULL && k == 1));
	g_free(sel);

	/* the search count ("i/total") and the prev/next buttons depend on
	   the selected rule */
	if (filtering.search_entry != NULL)
		prefs_filtering_search_update_feedback();

	/* only a single selected rule is reflected into the edit fields; with
	   none or several selected the fields are cleared, since the bulk
	   actions (move/delete/duplicate/enable) operate on the whole set */
	if (count != 1) {
		prefs_filtering_reset_dialog();
		return;
	}

	paths = gtk_tree_selection_get_selected_rows(selection, &model);
	if (paths != NULL) {
		prefs_filtering_select_row(list_view, (GtkTreePath *)paths->data);
		g_list_free_full(paths, (GDestroyNotify)gtk_tree_path_free);
	}
}

static gint prefs_filtering_list_btn_pressed(GtkWidget *widget, GdkEventButton *event,
				    GtkTreeView *list_view)
{
	if (event == NULL)
		return FALSE;

	/* left-button selection (including Ctrl/Shift multi-select and the
	   drag of a multiple selection) is left to GtkTreeView and
	   gtkut_list_view_drag_rows(); the edit fields follow through the
	   "changed" handler */

	/* right-button click */
	if (event->button == 3) {
		GtkTreeModel *model = gtk_tree_view_get_model(list_view);
		GtkTreeSelection *selection = gtk_tree_view_get_selection(list_view);
		GtkTreeIter iter;
		gboolean non_empty;
		gint *sel;
		gint k;

		/* for a real mouse click (widget != NULL): if the row under the
		   pointer is not part of the current selection, select just it;
		   an already-selected row keeps the whole (possibly multiple)
		   selection so the menu acts on all of it */
		if (widget != NULL) {
			GtkTreePath *path = NULL;

			if (gtk_tree_view_get_path_at_pos(list_view, event->x, event->y,
							  &path, NULL, NULL, NULL)) {
				if (!gtk_tree_selection_path_is_selected(selection, path)) {
					gtk_tree_selection_unselect_all(selection);
					gtk_tree_selection_select_path(selection, path);
				}
			}
			if (path)
				gtk_tree_path_free(path);
		}

		if (!prefs_filtering_popup_menu) {
			prefs_filtering_popup_action = cm_menu_create_action_group("PrefsFilteringPopup", prefs_filtering_popup_entries,
				G_N_ELEMENTS(prefs_filtering_popup_entries), (gpointer)list_view);
			MENUITEM_ADDUI("/Menus", "PrefsFilteringPopup", "PrefsFilteringPopup", GTK_UI_MANAGER_MENU)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "Delete", "PrefsFilteringPopup/Delete", GTK_UI_MANAGER_MENUITEM)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "DeleteAll", "PrefsFilteringPopup/DeleteAll", GTK_UI_MANAGER_MENUITEM)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "SepClip", NULL, GTK_UI_MANAGER_SEPARATOR)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "Cut", "PrefsFilteringPopup/Cut", GTK_UI_MANAGER_MENUITEM)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "Copy", "PrefsFilteringPopup/Copy", GTK_UI_MANAGER_MENUITEM)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "Paste", "PrefsFilteringPopup/Paste", GTK_UI_MANAGER_MENUITEM)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "SepDuplicate", NULL, GTK_UI_MANAGER_SEPARATOR)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "Duplicate", "PrefsFilteringPopup/Duplicate", GTK_UI_MANAGER_MENUITEM)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "SepEnable", NULL, GTK_UI_MANAGER_SEPARATOR)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "Enable", "PrefsFilteringPopup/Enable", GTK_UI_MANAGER_MENUITEM)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "Disable", "PrefsFilteringPopup/Disable", GTK_UI_MANAGER_MENUITEM)
#ifdef GENERIC_UMPC
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "Separator1", "PrefsFilteringPopup/---", GTK_UI_MANAGER_SEPARATOR)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "PageUp", "PrefsFilteringPopup/PageUp", GTK_UI_MANAGER_MENUITEM)
			MENUITEM_ADDUI("/Menus/PrefsFilteringPopup", "PageDown", "PrefsFilteringPopup/PageDown", GTK_UI_MANAGER_MENUITEM)
#endif
			prefs_filtering_popup_menu = gtk_menu_item_get_submenu(GTK_MENU_ITEM(
				gtk_ui_manager_get_widget(gtkut_ui_manager(), "/Menus/PrefsFilteringPopup")) );
		}

		/* grey out the per-selection items when no rule row is selected */
		sel = gtkut_list_view_get_selected_rows(list_view, &k);
		cm_menu_set_sensitive("PrefsFilteringPopup/Delete", (sel != NULL));
		cm_menu_set_sensitive("PrefsFilteringPopup/Duplicate", (sel != NULL));
		cm_menu_set_sensitive("PrefsFilteringPopup/Cut", (sel != NULL));
		cm_menu_set_sensitive("PrefsFilteringPopup/Copy", (sel != NULL));
		cm_menu_set_sensitive("PrefsFilteringPopup/Paste", (filtering_clip.items != NULL));
		cm_menu_set_sensitive("PrefsFilteringPopup/Enable", (sel != NULL));
		cm_menu_set_sensitive("PrefsFilteringPopup/Disable", (sel != NULL));
		g_free(sel);

		/* grey out some popup menu items if there is no row
		   (not counting the (New) one at row 0) */
		non_empty = gtk_tree_model_get_iter_first(model, &iter);
		if (non_empty)
			non_empty = gtk_tree_model_iter_next(model, &iter);
		cm_menu_set_sensitive("PrefsFilteringPopup/DeleteAll", non_empty);

		gtk_menu_popup_at_pointer(GTK_MENU(prefs_filtering_popup_menu), NULL);
		return TRUE;
	}
	return FALSE;
}

static gboolean prefs_filtering_list_popup_menu(GtkWidget *widget, gpointer data)
{
	GtkTreeView *list_view = (GtkTreeView *)data;
	GdkEventButton event;
	
	event.button = 3;
	event.time = gtk_get_current_event_time();
	
	prefs_filtering_list_btn_pressed(NULL, &event, list_view);

	return TRUE;
}

static void prefs_filtering_list_moved(GtkTreeView *list_view, gpointer data)
{
	modified = TRUE;
}

/*!
 *\brief	Create list view for filtering
 */
static GtkWidget *prefs_filtering_list_view_create(void)
{
	GtkTreeView *list_view;
	GtkTreeSelection *selector;
	GtkListStore *store = prefs_filtering_create_data_store();

	list_view = GTK_TREE_VIEW(gtk_tree_view_new_with_model(
				GTK_TREE_MODEL(store)));
	g_object_unref(store);
#ifdef GENERIC_UMPC
	g_object_set(list_view, "allow-checkbox-mode", FALSE, NULL);
#endif

	g_signal_connect(G_OBJECT(list_view), "popup-menu",
			 G_CALLBACK(prefs_filtering_list_popup_menu), list_view);
	g_signal_connect(G_OBJECT(list_view), "button-press-event",
			G_CALLBACK(prefs_filtering_list_btn_pressed), list_view);
	g_signal_connect(G_OBJECT(list_view), "key-press-event",
			G_CALLBACK(prefs_filtering_list_key_pressed), NULL);

	gtk_tree_view_set_reorderable(list_view, TRUE);
	gtkut_list_view_keep_first_row(list_view);
	
	/* drag-and-drop reordering of the selected rule(s): the reorderable
	   mode above provides the drag source, the drop highlight and the
	   auto-scroll; gtkut_list_view_drag_rows() moves a multiple selection
	   as a whole */
	gtkut_list_view_drag_rows(list_view, prefs_filtering_list_moved, NULL);

	selector = gtk_tree_view_get_selection(list_view);
	gtk_tree_selection_set_mode(selector, GTK_SELECTION_MULTIPLE);
	g_signal_connect(G_OBJECT(selector), "changed",
			 G_CALLBACK(prefs_filtering_row_selected), list_view);

	/* create the columns */
	prefs_filtering_create_list_view_columns(GTK_WIDGET(list_view));

	return GTK_WIDGET(list_view);
}

static void prefs_filtering_enable_toggled(GtkCellRendererToggle *widget,
		gchar *path,
		GtkWidget *list_view)
{
	GtkTreeIter iter;
	GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(list_view));
	gboolean enabled = TRUE;

	if (!gtk_tree_model_get_iter_from_string(model, &iter, path))
		return;

	gtk_tree_model_get(model, &iter,
			   PREFS_FILTERING_ENABLED, &enabled,
			   -1);

	gtk_list_store_set(GTK_LIST_STORE(model), &iter,
			   PREFS_FILTERING_ENABLED, !enabled,
			   -1);
}

static void prefs_filtering_create_list_view_columns(GtkWidget *list_view)
{
	GtkTreeViewColumn *column;
	GtkCellRenderer *renderer;

	renderer = gtk_cell_renderer_toggle_new();
	g_object_set(renderer,
		     "radio", FALSE,
		     "activatable", TRUE,
		     NULL);
	column = gtk_tree_view_column_new_with_attributes
		(_("Enable"), /* FIXME : Enable, Enabled, or 'E' ? */
		 renderer,
		 "active", PREFS_FILTERING_ENABLED,
		 NULL);
	gtk_tree_view_column_set_alignment (column, 0.5);
	gtk_tree_view_append_column(GTK_TREE_VIEW(list_view), column);
	g_signal_connect(G_OBJECT(renderer), "toggled",
			 G_CALLBACK(prefs_filtering_enable_toggled),
			 list_view);

	renderer = gtk_cell_renderer_text_new();
	column = gtk_tree_view_column_new_with_attributes
		(_("Name"),
		 renderer,
		 "text", PREFS_FILTERING_NAME,
		 NULL);
	gtk_tree_view_append_column(GTK_TREE_VIEW(list_view), column);
	gtk_tree_view_column_set_resizable(column, TRUE);

	renderer = gtk_cell_renderer_text_new();
	column = gtk_tree_view_column_new_with_attributes
		(_("Account"),
		 renderer,
		 "text", PREFS_FILTERING_ACCOUNT_NAME,
		 NULL);
	gtk_tree_view_append_column(GTK_TREE_VIEW(list_view), column);
	gtk_tree_view_column_set_resizable(column, TRUE);

	filtering.account_name_column = column;
		
	renderer = gtk_cell_renderer_text_new();
	column = gtk_tree_view_column_new_with_attributes
		(_("Rule"),
		 renderer,
		 "text", PREFS_FILTERING_RULE,
		 NULL);

	/* the search bar (above the list) is the only search mechanism; disable
	 * GtkTreeView's built-in type-ahead popup so typing is routed to the bar
	 * by prefs_filtering_list_key_pressed() instead */
	gtk_tree_view_set_enable_search(GTK_TREE_VIEW(list_view), FALSE);

	gtk_tree_view_append_column(GTK_TREE_VIEW(list_view), column);		
}

/*!
 *\brief	Triggered when a row has to be selected
 */
static void prefs_filtering_select_row(GtkTreeView *list_view, GtkTreePath *path)
{
	GtkTreeModel *model = gtk_tree_view_get_model(list_view);

	if (path && model) {
		GtkTreeSelection *selection;
		gboolean has_prop = FALSE;
		GtkTreeIter iter;

		/* select row */
		selection = gtk_tree_view_get_selection(list_view);
		gtk_tree_selection_select_path(selection, path);

		/* update dialog from selection */
		gtk_tree_model_get_iter(model, &iter, path);
		gtk_tree_model_get(model, &iter,
				   PREFS_FILTERING_PROP, &has_prop,
				   -1);

		if (has_prop) {
			FilteringProp *prop;
			gchar *filtering_str = NULL;
			gchar *name = NULL;
			gint account_id = 0;

			gtk_tree_model_get(model, &iter,
					   PREFS_FILTERING_RULE, &filtering_str,
					   PREFS_FILTERING_NAME, &name,
					   PREFS_FILTERING_ACCOUNT_ID, &account_id,
					   -1);

			prop = matcher_parser_get_filtering(filtering_str);
			if (prop) {
				if (prop->name != NULL)
					g_free(prop->name);
				prop->name = g_strdup(name);
				prop->account_id = account_id;
				prefs_filtering_select_set(prop);
				filteringprop_free(prop);
			}				
			g_free(name);
			g_free(filtering_str);
		} else
			prefs_filtering_reset_dialog();
	}
}
