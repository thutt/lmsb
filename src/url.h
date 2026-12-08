/* Copyright (c) 2026 Logic Magicians Software */
/*
 * lmsb is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with lmsb.  If not, see <https://www.gnu.org/licenses/>.
 */

/*
 * URLs: read an http or https page into the buffer through the curl program.
 * The address goes to curl in a configuration file with mode 0600 (it may
 * hold a user name and a password), never on the command line, where other
 * users could read it.  The job runs in the background (remote.h); the text
 * is put into the buffer when it arrives.
 */

#ifndef URL_H
#define URL_H

#include "remote.h"

#include <stddef.h>

/* Quote a value for a curl configuration file (double quotes, backslash
 * escapes).  Returns nonzero if it does not fit or has a control character. */
int
url_config_quote(const char *text, char *out, size_t size);


/* Whether the text is an http or https address which curl may be given.
 * Returns nonzero with a sentence in "message" if not. */
int
url_check(const char *url, char *message, size_t size);


/* Start the read of a URL into the buffer.  Returns zero when the job
 * started, nonzero with a sentence in "message" when it did not. */
int
url_read(struct net *net, const char *url, char *message, size_t size);


/* Run curl with a configuration text kept in a private file.  The label
 * is used in messages (it must not hold a secret).  Returns as url_read. */
int
url_run_curl(struct net *net, enum net_kind kind, const char *label,
             const char *config, char *message, size_t size);

#endif
