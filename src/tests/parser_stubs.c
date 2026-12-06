/*
 * Stand-ins for the parts of Claws Mail that the message parsers
 * (procheader.c, procmime.c, html.c, enriched.c) call but that a unit test
 * or a fuzzer does not need: the GUI, the folder tree, accounts, privacy
 * plugins. They let those objects link without the rest of the program.
 * prefs_common keeps its zero defaults; a test sets what it needs.
 */

#include "config.h"

#include <glib.h>

#include "procmsg.h"
#include "privacy.h"
#include "account.h"
#include "folder.h"
#include "prefs_common.h"
#include "alertpanel.h"
#include "prefs_filtering.h"

PrefsCommon prefs_common;

gboolean prefs_common_get_use_shred(void)
{
	return FALSE;
}

gboolean prefs_common_get_flush_metadata(void)
{
	return FALSE;
}

gboolean prefs_common_enable_log_standard(void)
{
	return FALSE;
}

gboolean prefs_common_enable_log_warning(void)
{
	return FALSE;
}

gboolean prefs_common_enable_log_error(void)
{
	return FALSE;
}

gboolean prefs_common_enable_log_status(void)
{
	return FALSE;
}

MsgInfo *procmsg_msginfo_new(void)
{
	MsgInfo *msginfo = g_new0(MsgInfo, 1);

	msginfo->refcnt = 1;
	return msginfo;
}

/* frees the same fields as the real one, which needs the folder tree */
void procmsg_msginfo_free(MsgInfo **msginfo_ptr)
{
	MsgInfo *msginfo = *msginfo_ptr;

	if (msginfo == NULL)
		return;
	if (--msginfo->refcnt > 0)
		return;

	g_free(msginfo->fromspace);
	g_free(msginfo->fromname);
	g_free(msginfo->date);
	g_free(msginfo->from);
	g_free(msginfo->to);
	g_free(msginfo->cc);
	g_free(msginfo->newsgroups);
	g_free(msginfo->subject);
	g_free(msginfo->msgid);
	g_free(msginfo->inreplyto);
	g_free(msginfo->xref);
	if (msginfo->extradata) {
		g_free(msginfo->extradata->returnreceiptto);
		g_free(msginfo->extradata->dispositionnotificationto);
		g_free(msginfo->extradata->list_post);
		g_free(msginfo->extradata->list_subscribe);
		g_free(msginfo->extradata->list_unsubscribe);
		g_free(msginfo->extradata->list_help);
		g_free(msginfo->extradata->list_archive);
		g_free(msginfo->extradata->list_owner);
		g_free(msginfo->extradata->partial_recv);
		g_free(msginfo->extradata->account_server);
		g_free(msginfo->extradata->account_login);
		g_free(msginfo->extradata->resent_from);
		g_free(msginfo->extradata);
	}
	g_slist_free_full(msginfo->references, g_free);
	g_slist_free(msginfo->tags);
	g_free(msginfo->plaintext_file);
	g_free(msginfo);
	*msginfo_ptr = NULL;
}

void procmsg_msginfo_set_flags(MsgInfo *msginfo, MsgPermFlags perm_flags,
			       MsgTmpFlags tmp_flags)
{
	msginfo->flags.perm_flags |= perm_flags;
	msginfo->flags.tmp_flags |= tmp_flags;
}

void procmsg_msginfo_add_avatar(MsgInfo *msginfo, gint type, const gchar *data)
{
}

gchar *procmsg_get_message_file_path(MsgInfo *msginfo)
{
	return NULL;
}

gboolean privacy_mimeinfo_is_signed(MimeInfo *mimeinfo)
{
	return FALSE;
}

gboolean privacy_mimeinfo_is_encrypted(MimeInfo *mimeinfo)
{
	return FALSE;
}

gint privacy_mimeinfo_decrypt(MimeInfo *mimeinfo)
{
	return -1;
}

const gchar *privacy_get_error(void)
{
	return "";
}

void privacy_free_signature_data(SignatureData *sig_data)
{
}

void privacy_free_privacydata(PrivacyData *privacydata)
{
}

void account_sigsep_matchlist_create(void)
{
}

void account_sigsep_matchlist_delete(void)
{
}

gboolean account_sigsep_matchlist_str_found(const gchar *str, const gchar *format)
{
	return FALSE;
}

gboolean folder_has_parent_of_type(FolderItem *item, SpecialFolderItemType type)
{
	return FALSE;
}

MsgInfo *folder_item_get_msginfo_by_msgid(FolderItem *item, const gchar *msgid)
{
	return NULL;
}

GList *folder_get_list(void)
{
	return NULL;
}

void alertpanel_error(const gchar *format, ...)
{
}

void prefs_filtering_rename_tag(const gchar *old_tag, const gchar *new_tag)
{
}
