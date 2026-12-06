#include "config.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "procheader.h"
#include "procmsg.h"
#include "utils.h"

static gchar *tmp_dir = NULL;

/* writes a message to a file of the test directory, returns its path */
static gchar *
write_message(const gchar *name, const gchar *text)
{
	gchar *path = g_build_filename(tmp_dir, name, NULL);

	g_assert_true(g_file_set_contents(path, text, -1, NULL));
	return path;
}

static MsgInfo *
parse_message(const gchar *name, const gchar *text)
{
	MsgFlags flags = { 0, 0 };
	gchar *path = write_message(name, text);
	MsgInfo *msginfo = procheader_parse_file(path, flags, TRUE, FALSE);

	g_unlink(path);
	g_free(path);
	g_assert_nonnull(msginfo);
	return msginfo;
}

static void
test_procheader_folded_subject(void)
{
	MsgInfo *msginfo = parse_message("folded",
		"From: a@example.org\n"
		"Subject: one\n"
		" two\n"
		"\tthree\n"
		"\n"
		"body\n");

	g_assert_cmpstr(msginfo->subject, ==, "one two three");
	procmsg_msginfo_free(&msginfo);
}

static void
test_procheader_repeated_headers(void)
{
	MsgInfo *msginfo = parse_message("repeated",
		"From: a@example.org\n"
		"To: b@example.org\n"
		"To: c@example.org\n"
		"Cc: d@example.org\n"
		"Cc: e@example.org\n"
		"Newsgroups: g1\n"
		"Newsgroups: g2\n"
		"\n"
		"body\n");

	g_assert_cmpstr(msginfo->to, ==, "b@example.org, c@example.org");
	g_assert_cmpstr(msginfo->cc, ==, "d@example.org, e@example.org");
	g_assert_cmpstr(msginfo->newsgroups, ==, "g1,g2");
	procmsg_msginfo_free(&msginfo);
}

/* a From that decodes to more than 100 KB (alloca limit): no NULL fromname */
static void
test_procheader_long_from(void)
{
	GString *text = g_string_new("From: ");
	MsgInfo *msginfo;
	gint i;

	for (i = 0; i < 2500; i++)
		g_string_append(text, i ? "\n =?UTF-8?B?QUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFB?="
				     : "=?UTF-8?B?QUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFB?=");
	g_string_append(text, " <a@example.org>\nSubject: s\n\nbody\n");
	msginfo = parse_message("longfrom", text->str);
	g_assert_nonnull(msginfo->fromname);
	g_assert_cmpuint(strlen(msginfo->from), >, 100000);
	procmsg_msginfo_free(&msginfo);
	g_string_free(text, TRUE);
}

/* a folded Date header of several MB: no stack-sized copy of it */
static void
test_procheader_huge_date(void)
{
	GString *text = g_string_new("From: a@example.org\nDate: Fri, 13 Nov 2026 12:00:00 +0000 (");
	MsgInfo *msginfo;
	gint i;

	for (i = 0; i < 940; i++) {
		g_string_append(text, "\n ");
		g_string_append_printf(text, "%07990d", 0);
	}
	g_string_append(text, ")\nSubject: s\n\nbody\n");
	msginfo = parse_message("hugedate", text->str);
	g_assert_cmpint(msginfo->date_t, >, 0);
	procmsg_msginfo_free(&msginfo);
	g_string_free(text, TRUE);
}

/* an ISO-2022-JP encoded word decoding to 60000 bytes of UTF-8 */
static void
test_procheader_large_jis_subject(void)
{
	GString *jis = g_string_new("\033$B");
	GString *text = g_string_new("From: a@example.org\nSubject: =?ISO-2022-JP?B?");
	MsgInfo *msginfo;
	gchar *b64;
	gsize i;
	gint j;

	for (j = 0; j < 20000; j++)
		g_string_append(jis, "0!");
	g_string_append(jis, "\033(B");
	b64 = g_base64_encode((guchar *)jis->str, jis->len);
	/* folded: header lines are read in chunks */
	for (i = 0; i < strlen(b64); i += 4000) {
		if (i)
			g_string_append(text, "\n ");
		g_string_append_len(text, b64 + i, MIN(4000, strlen(b64) - i));
	}
	g_string_append(text, "?=\n\nbody\n");
	msginfo = parse_message("jis", text->str);
	g_assert_true(g_utf8_validate(msginfo->subject, -1, NULL));
	g_assert_cmpuint(strlen(msginfo->subject), ==, 60000);
	procmsg_msginfo_free(&msginfo);
	g_free(b64);
	g_string_free(jis, TRUE);
	g_string_free(text, TRUE);
}

int
main(int argc, char *argv[])
{
	int ret;

	g_test_init(&argc, &argv, NULL);

	tmp_dir = g_dir_make_tmp("procheader_test-XXXXXX", NULL);
	g_assert_nonnull(tmp_dir);
	set_rc_dir(tmp_dir);

	g_test_add_func("/core/procheader/folded_subject",
			test_procheader_folded_subject);
	g_test_add_func("/core/procheader/repeated_headers",
			test_procheader_repeated_headers);
	g_test_add_func("/core/procheader/long_from",
			test_procheader_long_from);
	g_test_add_func("/core/procheader/huge_date",
			test_procheader_huge_date);
	g_test_add_func("/core/procheader/large_jis_subject",
			test_procheader_large_jis_subject);

	ret = g_test_run();
	g_rmdir(tmp_dir);
	g_free(tmp_dir);
	return ret;
}
