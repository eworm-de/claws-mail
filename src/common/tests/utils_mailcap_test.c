#include "config.h"

#include <stdio.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "utils.h"

#include "mock_prefs_common_get_use_shred.h"
#include "mock_prefs_common_get_flush_metadata.h"

/* a ~/.mailcap with an empty type field, a test= command holding other
   %-sequences than %s, and a last line without command or line end */
static const gchar *mailcap_text =
	"; viewer0 %s\n"
	"application/x-claws-test1; viewer1 %s; test=test -n '%t' -a -n %s\n"
	"application/x-claws-test3";

static void
test_mailcap_test_command(void)
{
	gchar *cmd = mailcap_get_command_for_type("application/x-claws-test1",
						  "/nonexistent/file");

	g_assert_cmpstr(cmd, ==, "viewer1 %s");
	g_free(cmd);
}

static void
test_mailcap_type_without_command(void)
{
	gchar *cmd = mailcap_get_command_for_type("application/x-claws-test3",
						  "/nonexistent/file");

	g_assert_null(cmd);
}

int
main(int argc, char *argv[])
{
	gchar *home, *path;
	int ret;

	g_test_init(&argc, &argv, NULL);

	home = g_dir_make_tmp("utils_mailcap_test-XXXXXX", NULL);
	g_assert_nonnull(home);
	path = g_build_filename(home, ".mailcap", NULL);
	g_assert_true(g_file_set_contents(path, mailcap_text, -1, NULL));
	g_setenv("HOME", home, TRUE);

	g_test_add_func("/common/utils/mailcap/test_command",
			test_mailcap_test_command);
	g_test_add_func("/common/utils/mailcap/type_without_command",
			test_mailcap_type_without_command);

	ret = g_test_run();
	g_unlink(path);
	g_rmdir(home);
	g_free(path);
	g_free(home);
	return ret;
}
