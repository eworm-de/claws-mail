#include "config.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "procmime.h"
#include "prefs_common.h"
#include "utils.h"
#include "file-utils.h"

static gchar *tmp_dir = NULL;

static MimeInfo *
scan_message(const gchar *name, const gchar *text)
{
	gchar *path = g_build_filename(tmp_dir, name, NULL);
	MimeInfo *mimeinfo;

	g_assert_true(g_file_set_contents(path, text, -1, NULL));
	mimeinfo = procmime_scan_file(path);
	g_assert_nonnull(mimeinfo);
	g_free(path);
	return mimeinfo;
}

/* the decoded text of the first text part, NULL if none */
static gchar *
first_text(MimeInfo *mimeinfo)
{
	MimeInfo *part;

	for (part = mimeinfo; part != NULL; part = procmime_mimeinfo_next(part)) {
		FILE *fp;
		GString *out;
		gchar buf[1024];
		gsize got;

		if (part->type != MIMETYPE_TEXT)
			continue;
		fp = procmime_get_text_content(part);
		if (fp == NULL)
			return NULL;
		out = g_string_new(NULL);
		while ((got = fread(buf, 1, sizeof(buf), fp)) > 0)
			g_string_append_len(out, buf, got);
		claws_fclose(fp);
		return g_string_free(out, FALSE);
	}
	return NULL;
}

/* empty lines in format=flowed text with delsp=yes are hard breaks */
static void
test_procmime_flowed_empty_line(void)
{
	MimeInfo *mimeinfo = scan_message("flowed",
		"Content-Type: text/plain; charset=us-ascii; format=flowed; delsp=yes\n"
		"\n"
		"one \n"
		"two\n"
		"\n"
		"three\n");
	gchar *text = first_text(mimeinfo);

	g_assert_cmpstr(text, ==, "onetwo\n\nthree\n");
	g_free(text);
	procmime_mimeinfo_free_all(&mimeinfo);
}

/* a parameter with an empty name is ignored, the others are kept */
static void
test_procmime_empty_parameter_name(void)
{
	MimeInfo *mimeinfo = scan_message("emptyparam",
		"Content-Type: text/plain; =x; charset=us-ascii\n"
		"\n"
		"body\n");

	/* the top node is the message, its first child the body part */
	MimeInfo *part = procmime_mimeinfo_next(mimeinfo);

	g_assert_nonnull(part);
	g_assert_cmpint(part->type, ==, MIMETYPE_TEXT);
	g_assert_cmpstr(procmime_mimeinfo_get_parameter(part, "charset"), ==, "us-ascii");
	procmime_mimeinfo_free_all(&mimeinfo);
}

/* an RFC 2231 value ending in '%' is decoded without reading past it
 * (as the last parameter of a part, the byte after it is outside the
 * allocation) */
static void
test_procmime_rfc2231_trailing_percent(void)
{
	MimeInfo *mimeinfo = scan_message("rfc2231",
		"Content-Type: multipart/mixed; boundary=\"b\"\n"
		"\n"
		"--b\n"
		"Content-Type: text/plain\n"
		"\n"
		"text\n"
		"--b\n"
		"Content-Type: application/octet-stream;name*=x%\n"
		"\n"
		"data\n"
		"--b--\n");
	MimeInfo *part;
	const gchar *name = NULL;

	for (part = mimeinfo; part != NULL; part = procmime_mimeinfo_next(part))
		if (part->type == MIMETYPE_APPLICATION)
			name = procmime_mimeinfo_get_parameter(part, "name");
	g_assert_cmpstr(name, ==, "x?");
	procmime_mimeinfo_free_all(&mimeinfo);
}

/* the number of parts parsed per message is bounded */
static void
test_procmime_many_parts(void)
{
	GString *text = g_string_new("Content-Type: multipart/mixed; boundary=\"b\"\n\n");
	MimeInfo *mimeinfo, *part;
	gint count = 0;
	gint i;

	for (i = 0; i < 20000; i++)
		g_string_append(text, "--b\n\n");
	g_string_append(text, "--b--\n");
	mimeinfo = scan_message("manyparts", text->str);
	for (part = mimeinfo; part != NULL; part = procmime_mimeinfo_next(part))
		count++;
	g_assert_cmpint(count, <=, 10002);
	procmime_mimeinfo_free_all(&mimeinfo);
	g_string_free(text, TRUE);
}

/* an HTML part ending in '<' inside <style> converts without over-read */
static void
test_procmime_html_style_lt(void)
{
	MimeInfo *mimeinfo = scan_message("htmlstyle",
		"Content-Type: text/html; charset=us-ascii\n"
		"\n"
		"<p>visible</p><style>x{}<");
	gchar *text = first_text(mimeinfo);

	g_assert_nonnull(text);
	g_assert_nonnull(strstr(text, "visible"));
	g_free(text);
	procmime_mimeinfo_free_all(&mimeinfo);
}

int
main(int argc, char *argv[])
{
	int ret;

	g_test_init(&argc, &argv, NULL);

	tmp_dir = g_dir_make_tmp("procmime_test-XXXXXX", NULL);
	g_assert_nonnull(tmp_dir);
	set_rc_dir(tmp_dir);
	g_assert_cmpint(g_mkdir_with_parents(get_tmp_dir(), 0700), ==, 0);
	g_assert_cmpint(g_mkdir_with_parents(get_mime_tmp_dir(), 0700), ==, 0);
	prefs_common.respect_flowed_format = TRUE;

	g_test_add_func("/core/procmime/flowed_empty_line",
			test_procmime_flowed_empty_line);
	g_test_add_func("/core/procmime/empty_parameter_name",
			test_procmime_empty_parameter_name);
	g_test_add_func("/core/procmime/rfc2231_trailing_percent",
			test_procmime_rfc2231_trailing_percent);
	g_test_add_func("/core/procmime/many_parts",
			test_procmime_many_parts);
	g_test_add_func("/core/procmime/html_style_lt",
			test_procmime_html_style_lt);

	ret = g_test_run();
	remove_dir_recursive(tmp_dir);
	g_free(tmp_dir);
	return ret;
}
