/*
 * Claws Mail -- a GTK based, lightweight, and fast e-mail client
 * Copyright (C) 2016 Ricardo Mones and the Claws Mail Team
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifdef HAVE_CONFIG_H
#  include "config.h"
#include "claws-features.h"
#endif

#include <glib.h>
#include <curl/curl.h>
#include <pthread.h>
#ifdef G_OS_WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#endif

#include <common/claws.h>
#include <prefs_common.h>
#include <file-utils.h>

#include "libravatar.h"
#include "libravatar_prefs.h"
#include "libravatar_missing.h"
#include "libravatar_image.h"

static size_t write_image_data_cb(void *ptr, size_t size, size_t nmemb, void *stream)
{
	size_t written;
	long sofar = ftell((FILE *)stream);

	/* returning less than given aborts the transfer (write error) */
	if (sofar < 0 || sofar + size * nmemb > MAX_AVATAR_SIZE) {
		debug_print("avatar larger than %ld bytes, aborting\n", MAX_AVATAR_SIZE);
		return 0;
	}
	written = claws_fwrite(ptr, size, nmemb, (FILE *)stream);
	debug_print("received %"G_GSIZE_FORMAT" bytes from avatar server\n", written);

	return written;
}

/* TRUE for an address of this host or of a local network: loopback,
   unspecified, private, shared (CGNAT), link-local, IPv6 unique local,
   and IPv4-mapped IPv6 forms of those */
static gboolean address_is_local(const struct sockaddr *sa)
{
	if (sa->sa_family == AF_INET) {
		const guint8 *a = (const guint8 *)
			&((const struct sockaddr_in *)sa)->sin_addr;

		return a[0] == 0 || a[0] == 10 || a[0] == 127
			|| (a[0] == 100 && (a[1] & 0xc0) == 64)
			|| (a[0] == 169 && a[1] == 254)
			|| (a[0] == 172 && (a[1] & 0xf0) == 16)
			|| (a[0] == 192 && a[1] == 168);
	}
	if (sa->sa_family == AF_INET6) {
		const guint8 *a = (const guint8 *)
			&((const struct sockaddr_in6 *)sa)->sin6_addr;
		static const guint8 mapped[12] =
			{ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };
		static const guint8 zero[15] = { 0 };

		if (memcmp(a, mapped, sizeof(mapped)) == 0) {
			struct sockaddr_in sin;

			memset(&sin, 0, sizeof(sin));
			sin.sin_family = AF_INET;
			memcpy(&sin.sin_addr, a + 12, 4);
			return address_is_local((const struct sockaddr *)&sin);
		}
		return (memcmp(a, zero, sizeof(zero)) == 0 && a[15] <= 1)
			|| (a[0] & 0xfe) == 0xfc
			|| (a[0] == 0xfe && (a[1] & 0xc0) == 0x80);
	}
	return FALSE;
}

/* curl's socket opener, for servers that must not be local: called for
   every connection (redirects included) with the address curl resolved */
static curl_socket_t open_public_socket_cb(void *clientp, curlsocktype purpose,
					   struct curl_sockaddr *address)
{
	if (purpose == CURLSOCKTYPE_IPCXN && address_is_local(&address->addr)) {
		debug_print("refusing to fetch an avatar from a local address\n");
		return CURL_SOCKET_BAD;
	}
	return socket(address->family, address->socktype, address->protocol);
}

static GdkPixbuf *image_pixbuf_from_filename(const gchar *filename)
{
	GdkPixbuf *picture = NULL;
	GError *error = NULL;
	gint w, h;

	gdk_pixbuf_get_file_info(filename, &w, &h);

	if (w != AVATAR_SIZE || h != AVATAR_SIZE)
		/* server can provide a different size from the requested in URL */
		picture = gdk_pixbuf_new_from_file_at_scale(
				filename, AVATAR_SIZE, AVATAR_SIZE, TRUE, &error);
	else	/* exact size */
		picture = gdk_pixbuf_new_from_file(filename, &error);

	if (error != NULL) {
		g_warning("failed to load image '%s': %s", filename, error->message);
		g_error_free(error);
	} else {
		if (!picture)
			g_warning("failed to load image '%s': no error returned!", filename);
	}

	return picture;
}

static GdkPixbuf *pixbuf_from_url(const gchar *url, const gchar *md5, const gchar *filename,
				  gboolean public_only) {
	GdkPixbuf *image = NULL;
	FILE *file;
	CURL *curl;
	CURLcode res;
	long filesize;

	file = claws_fopen(filename, "wb");
	if (file == NULL) {
		g_warning("could not open '%s' for writing", filename);
		return NULL;
	}
	curl = curl_easy_init();
	if (curl == NULL) {
		g_warning("could not initialize curl to get image from URL");
		unlink(filename);
		claws_fclose(file);
		return NULL;
	}

	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_image_data_cb);
	/* make sure timeout is less than general IO timeout */
	curl_easy_setopt(curl, CURLOPT_TIMEOUT,
			(libravatarprefs.timeout == 0
				|| libravatarprefs.timeout
					> prefs_common_get_prefs()->io_timeout_secs)
			? prefs_common_get_prefs()->io_timeout_secs
			: libravatarprefs.timeout);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1);
	if (public_only)
		curl_easy_setopt(curl, CURLOPT_OPENSOCKETFUNCTION, open_public_socket_cb);

	if (libravatarprefs.allow_redirects) {
		long maxredirs = (libravatarprefs.default_mode == DEF_MODE_URL)
			? libravatarprefs.max_redirects_url
			: ((libravatarprefs.default_mode == DEF_MODE_MM)
				? libravatarprefs.max_redirects_mm
				: libravatarprefs.max_redirects_url);
		debug_print("setting max redirects to %ld\n", maxredirs);
		curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
		curl_easy_setopt(curl, CURLOPT_MAXREDIRS, maxredirs);
	}
	curl_easy_setopt(curl, CURLOPT_FILE, file);
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L); /* fail on HTTP error */
#ifdef G_OS_WIN32
	curl_easy_setopt(curl, CURLOPT_CAINFO, claws_ssl_get_cert_file());
#endif
	debug_print("retrieving URL to file: %s -> %s\n", url, filename);
	res = curl_easy_perform(curl);
	if (res != CURLE_OK) {
		debug_print("curl_easy_perfom failed: %s\n", curl_easy_strerror(res));
		unlink(filename);
		claws_fclose(file);
		missing_add_md5(libravatarmisses, md5);
	} else {
		filesize = ftell(file);
		claws_safe_fclose(file);
		if (filesize < MIN_PNG_SIZE) {
			debug_print("not enough data for an avatar image: %ld bytes\n", filesize);
			missing_add_md5(libravatarmisses, md5);
		} else {
			image = image_pixbuf_from_filename(filename);
		}

		if (!libravatarprefs.cache_icons || filesize < MIN_PNG_SIZE) {
			if (g_unlink(filename) < 0)
				g_warning("failed to delete cache file '%s'", filename);
		}
	}

	curl_easy_cleanup(curl);

	return image;
}

static void *get_image_thread(void *arg) {
	AvatarImageFetch *ctx = (AvatarImageFetch *)arg;

	/* get image */
	ctx->pixbuf = pixbuf_from_url(ctx->url, ctx->md5, ctx->filename,
				      ctx->public_only);
	/* done here */
	ctx->ready = TRUE;

	return arg;
}

GdkPixbuf *libravatar_image_fetch(AvatarImageFetch *ctx)
{
#ifdef USE_PTHREAD
	pthread_t pt;
#endif

	g_return_val_if_fail(ctx != NULL, NULL);

#ifdef USE_PTHREAD
	if (pthread_create(&pt, NULL, get_image_thread, (void *)ctx) != 0) {
		debug_print("synchronous image fetching (couldn't create thread)\n");
		get_image_thread(ctx);
	} else {
		debug_print("waiting for thread completion\n");
		/*
		while (!ctx->ready ) {
			claws_do_idle();
		}
		*/
		pthread_join(pt, NULL);
		debug_print("thread completed\n");
	}
#else
	debug_print("synchronous image fetching (pthreads unavailable)\n");
	get_image_thread(ctx);
#endif
	if (ctx->pixbuf == NULL) {
		g_warning("could not get image");
	}
	return ctx->pixbuf;
}
