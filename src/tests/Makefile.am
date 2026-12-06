include $(top_srcdir)/tests.mk

common_ldadd = \
	$(GLIB_LIBS)

AM_CPPFLAGS = \
	$(GLIB_CFLAGS) \
	$(GTK_CFLAGS) \
	$(ENCHANT_CFLAGS) \
	-I$(top_srcdir)/src \
	-I$(top_srcdir)/src/common \
	-I$(top_srcdir)/src/gtk

# the message parsers, linked with stand-ins for the rest of the program
parser_ldadd = \
	../procheader.o ../procmime.o ../html.o ../enriched.o ../entity.o \
	../common/utils.o ../common/codeconv.o ../common/unmime.o \
	../common/quoted-printable.o ../common/uuencode.o ../common/file-utils.o \
	../common/hooks.o ../common/log.o ../common/tags.o ../common/prefs.o \
	$(GTK_LIBS) $(GLIB_LIBS)

TEST_PROGS += entity_test
entity_test_SOURCES = entity_test.c
entity_test_LDADD = $(common_ldadd) ../entity.o

TEST_PROGS += procheader_test
procheader_test_SOURCES = procheader_test.c parser_stubs.c
procheader_test_LDADD = $(parser_ldadd)

TEST_PROGS += procmime_test
procmime_test_SOURCES = procmime_test.c parser_stubs.c
procmime_test_LDADD = $(parser_ldadd)

noinst_PROGRAMS = $(TEST_PROGS)

.PHONY: test
