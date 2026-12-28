#define _GNU_SOURCE
#include "aios_net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/error.h"

#ifndef AIOS_CA
#define AIOS_CA "/etc/ssl/certs/ca-certificates.crt"
#endif

static long dechunk(char *b, long n)
{
	char *r = b, *w = b, *end = b + n;
	while (r < end) {
		long sz = strtol(r, NULL, 16);
		char *nl = memchr(r, '\n', end - r);
		if (!nl) break;
		r = nl + 1;
		if (sz <= 0 || r + sz > end) break;
		memmove(w, r, sz); w += sz; r += sz;
		if (r < end && *r == '\r') r++;
		if (r < end && *r == '\n') r++;
	}
	return w - b;
}

static long get1(const char *url, char *body, size_t max, char *err, size_t el, char *redir, size_t rl)
{
	char host[256], path[2048];
	if (strncmp(url, "https://", 8)) { snprintf(err, el, "https only"); return -1; }
	const char *h = url + 8, *s = strchr(h, '/');
	size_t hn = s ? (size_t)(s - h) : strlen(h);
	if (!hn || hn >= sizeof host) { snprintf(err, el, "bad url"); return -1; }
	memcpy(host, h, hn); host[hn] = 0;
	snprintf(path, sizeof path, "%s", s ? s : "/");

	static int init; static mbedtls_x509_crt ca; static mbedtls_entropy_context ent; static mbedtls_ctr_drbg_context drbg;
	if (!init) {
		mbedtls_x509_crt_init(&ca);
		if (mbedtls_x509_crt_parse_file(&ca, AIOS_CA) < 0) { snprintf(err, el, "no certificate list"); return -1; }
		mbedtls_entropy_init(&ent); mbedtls_ctr_drbg_init(&drbg);
		mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &ent, (const unsigned char *)"aios", 4);
		init = 1;
	}
	mbedtls_net_context net; mbedtls_ssl_context ssl; mbedtls_ssl_config conf;
	mbedtls_net_init(&net); mbedtls_ssl_init(&ssl); mbedtls_ssl_config_init(&conf);
	long ret = -1; int r; char eb[100];
	if ((r = mbedtls_net_connect(&net, host, "443", MBEDTLS_NET_PROTO_TCP))) { snprintf(err, el, "No internet connection"); goto out; }
	mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
	mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
	mbedtls_ssl_conf_ca_chain(&conf, &ca, NULL);
	mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
	mbedtls_ssl_conf_read_timeout(&conf, 15000);
	mbedtls_ssl_setup(&ssl, &conf);
	mbedtls_ssl_set_hostname(&ssl, host);
	mbedtls_ssl_set_bio(&ssl, &net, mbedtls_net_send, NULL, mbedtls_net_recv_timeout);
	while ((r = mbedtls_ssl_handshake(&ssl)))
		if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) {
			mbedtls_strerror(r, eb, sizeof eb); snprintf(err, el, "Secure connection failed (clock right?)"); goto out; }
	char req[2600];
	int n = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: aios/1\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n", path, host);
	if (mbedtls_ssl_write(&ssl, (unsigned char *)req, n) != n) { snprintf(err, el, "send failed"); goto out; }
	size_t got = 0;
	for (;;) {
		if (got >= max - 1) break;
		r = mbedtls_ssl_read(&ssl, (unsigned char *)body + got, max - 1 - got);
		if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
		if (r <= 0) break;
		got += r;
	}
	body[got] = 0;
	char *he = strstr(body, "\r\n\r\n");
	if (!he) { snprintf(err, el, "bad reply"); goto out; }
	*he = 0;
	int status = 0; sscanf(body, "HTTP/%*s %d", &status);
	if (status >= 300 && status < 400) {
		char *l = strcasestr(body, "\r\nlocation:");
		if (l) { l += 11; while (*l == ' ') l++; size_t k = strcspn(l, "\r\n"); if (k >= rl) k = rl - 1; memcpy(redir, l, k); redir[k] = 0; ret = -2; }
		goto out;
	}
	if (status != 200) { snprintf(err, el, "Server answered %d", status); goto out; }
	int chunked = strcasestr(body, "transfer-encoding: chunked") != NULL;
	long blen = got - (he + 4 - body);
	memmove(body, he + 4, blen);
	body[blen] = 0;
	if (chunked) { blen = dechunk(body, blen); body[blen] = 0; }
	ret = blen;
out:
	mbedtls_ssl_close_notify(&ssl);
	mbedtls_net_free(&net); mbedtls_ssl_free(&ssl); mbedtls_ssl_config_free(&conf);
	return ret;
}

long aios_https_get(const char *url, char *body, size_t max, char *err, size_t el)
{
	char u[2048], red[2048];
	snprintf(u, sizeof u, "%s", url);
	err[0] = 0;
	for (int i = 0; i < 4; i++) {
		red[0] = 0;
		long r = get1(u, body, max, err, el, red, sizeof red);
		if (r != -2) return r;
		snprintf(u, sizeof u, "%s", red);
	}
	snprintf(err, el, "too many redirects");
	return -1;
}
