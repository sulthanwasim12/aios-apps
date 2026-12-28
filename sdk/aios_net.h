/* HTTPS GET for AIOS apps (mbedTLS, certificate checked against
 * /etc/ssl/certs/ca-certificates.crt). Returns body length, or -1 with a
 * message in err. Handles redirects and chunked replies. */
#ifndef AIOS_NET_H
#define AIOS_NET_H
#include <stddef.h>
long aios_https_get(const char *url, char *body, size_t max, char *err, size_t errlen);
#endif
