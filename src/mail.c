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

/* Mail through curl.  See mail.h. */

#define _POSIX_C_SOURCE 200809L

#include "mail.h"

#include "config.h"
#include "url.h"
#include "conv.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAIL_CONFIG 8192
#define MAILBOX_MAX 512


int
mail_config_directory(char *directory, size_t size)
{
    char file[PATH_MAX];
    char *slash;

    if (config_default_path(getenv("LMSB_CONFIG"), getenv("HOME"), file,
                            sizeof file) != 0) {
        return 1;
    }
    slash = strrchr(file, '/');
    if (slash == NULL || slash == file) {
        return 1;
    }
    *slash = '\0';
    if (strlen(file) >= size) {
        return 1;
    }
    memcpy(directory, file, strlen(file) + 1);

    return 0;
}


/* Whether the account name is a plain word. */
static int
name_is_good(const char *name)
{
    size_t i;

    if (name[0] == '\0' || strlen(name) > 64) {
        return 0;
    }
    for (i = 0; name[i] != '\0'; i++) {
        unsigned char c = conv_uchar(name[i]);

        if (isalnum(c) == 0 && c != '.' && c != '_' && c != '-') {
            return 0;
        }
    }

    return name[0] != '.';
}


/* Copy a value into a field; returns nonzero if it does not fit. */
static int
put_field(char *field, size_t size, const char *value)
{
    if (strlen(value) >= size) {
        return 1;
    }
    memcpy(field, value, strlen(value) + 1);

    return 0;
}


/* Set one key of the account.  Returns nonzero for an unknown key or a value
 * which does not fit; the message never has the value. */
static int
set_key(struct mail_account *account, const char *key, const char *value)
{
    if (strcmp(key, "protocol") == 0) {
        return put_field(account->protocol, sizeof account->protocol, value);
    }
    if (strcmp(key, "host") == 0) {
        return put_field(account->host, sizeof account->host, value);
    }
    if (strcmp(key, "port") == 0) {
        return put_field(account->port, sizeof account->port, value);
    }
    if (strcmp(key, "user") == 0) {
        return put_field(account->user, sizeof account->user, value);
    }
    if (strcmp(key, "password") == 0) {
        return put_field(account->password, sizeof account->password, value);
    }
    if (strcmp(key, "token") == 0) {
        return put_field(account->token, sizeof account->token, value);
    }
    if (strcmp(key, "tls") == 0) {
        return put_field(account->tls, sizeof account->tls, value);
    }

    return 1;
}


/* Read the lines of the text into the account.  Returns the number of the
 * line which is wrong, or zero. */
static size_t
parse_account(char *text, struct mail_account *account)
{
    size_t number = 0;
    char *line = text;

    while (line != NULL && *line != '\0') {
        char *next = strchr(line, '\n');
        char *equal;
        char *key;
        char *value;
        size_t length;

        number++;
        if (next != NULL) {
            *next = '\0';
            next++;
        }
        length = strlen(line);
        if (length > 0 && line[length - 1] == '\r') {
            line[length - 1] = '\0';
        }
        while (*line == ' ' || *line == '\t') {
            line++;
        }
        if (*line != '\0' && *line != '#') {
            equal = strchr(line, '=');
            if (equal == NULL) {
                return number;
            }
            *equal = '\0';
            key = line;
            value = equal + 1;
            length = strlen(key);
            while (length > 0 && (key[length - 1] == ' ' ||
                                  key[length - 1] == '\t')) {
                key[length - 1] = '\0';
                length--;
            }
            while (*value == ' ' || *value == '\t') {
                value++;
            }
            length = strlen(value);
            while (length > 0 && (value[length - 1] == ' ' ||
                                  value[length - 1] == '\t')) {
                value[length - 1] = '\0';
                length--;
            }
            if (set_key(account, key, value) != 0) {
                return number;
            }
        }
        line = next;
    }

    return 0;
}


int
mail_load_account(const char *directory, const char *name,
                  struct mail_account *account, char *message, size_t size)
{
    char path[PATH_MAX];
    char text[MAIL_CONFIG];
    struct stat info;
    FILE *stream;
    size_t length;
    size_t bad;
    int n;

    memset(account, 0, sizeof *account);
    if (name_is_good(name) == 0) {
        snprintf(message, size, "The account name is not good (letters, "
                 "digits and . _ - only).");

        return 1;
    }
    n = snprintf(path, sizeof path, "%s/mail-%s", directory, name);
    if (n < 0 || conv_size(n) >= sizeof path) {
        snprintf(message, size, "The account file name is too long.");

        return 1;
    }
    if (stat(path, &info) != 0) {
        snprintf(message, size, "There is no account file %s.", path);

        return 1;
    }
    if (S_ISREG(info.st_mode) == 0 || info.st_uid != geteuid() ||
        (info.st_mode & 077) != 0) {
        snprintf(message, size, "The account file %s must be a file of yours "
                 "with mode 0600 (chmod 600).", path);

        return 1;
    }
    stream = fopen(path, "r");
    if (stream == NULL) {
        snprintf(message, size, "Cannot read the account file %s.", path);

        return 1;
    }
    length = fread(text, 1, sizeof text - 1, stream);
    n = feof(stream);
    fclose(stream);
    if (n == 0) {
        snprintf(message, size, "The account file %s is too large.", path);

        return 1;
    }
    text[length] = '\0';
    bad = parse_account(text, account);
    memset(text, 0, sizeof text);
    if (bad != 0) {
        snprintf(message, size, "%s: line %zu is not good (key = value; keys "
                 "are protocol, host, port, user, password, token, tls).", path,
                 bad);

        return 1;
    }
    if (account->protocol[0] == '\0') {
        snprintf(account->protocol, sizeof account->protocol, "imaps");
    }
    if (strcmp(account->protocol, "imap") != 0 &&
        strcmp(account->protocol, "imaps") != 0 &&
        strcmp(account->protocol, "pop3") != 0 &&
        strcmp(account->protocol, "pop3s") != 0) {
        snprintf(message, size, "%s: the protocol is imap, imaps, pop3 or "
                 "pop3s.", path);

        return 1;
    }
    if (account->tls[0] == '\0') {
        snprintf(account->tls, sizeof account->tls, "required");
    }
    if (strcmp(account->tls, "required") != 0 &&
        (strcmp(account->tls, "none") != 0 ||
         (strcmp(account->host, "localhost") != 0 &&
          strcmp(account->host, "127.0.0.1") != 0))) {
        snprintf(message, size, "%s: tls is required, or none for a server "
                 "on this computer (localhost or 127.0.0.1).", path);

        return 1;
    }
    if (account->host[0] == '\0' || account->user[0] == '\0' ||
        (account->password[0] == '\0' && account->token[0] == '\0')) {
        snprintf(message, size, "%s: host, user and a password or a token "
                 "are needed.", path);

        return 1;
    }

    return 0;
}


/* Write a mailbox name into the path of a URL, with the characters which
 * are not safe as %XX.  Returns nonzero if it does not fit. */
static int
encode_path(const char *text, char *out, size_t size)
{
    size_t used = 0;
    size_t i;

    for (i = 0; text[i] != '\0'; i++) {
        unsigned char c = conv_uchar(text[i]);

        if (isalnum(c) != 0 || c == '.' || c == '_' || c == '-' ||
            c == '/' || c == '~') {
            if (used + 2 > size) {
                return 1;
            }
            out[used] = text[i];
            used++;
        } else {
            if (used + 4 > size) {
                return 1;
            }
            snprintf(out + used, size - used, "%%%02X", c);
            used += 3;
        }
    }
    out[used] = '\0';

    return 0;
}


/* Whether the host is made of safe characters (it goes into a URL). */
static int
host_is_good(const char *host)
{
    size_t i;

    for (i = 0; host[i] != '\0'; i++) {
        unsigned char c = conv_uchar(host[i]);

        if (isalnum(c) == 0 && c != '.' && c != '-' && c != '_') {
            return 0;
        }
    }

    return host[0] != '\0';
}


int
mail_curl_config(const struct mail_account *account, const char *mailbox,
                 long number, char *config, size_t size)
{
    char encoded[MAILBOX_MAX * 3];
    char url[MAILBOX_MAX * 4];
    char quoted_url[MAILBOX_MAX * 8];
    char credential[1024];
    char quoted_user[1024];
    char quoted_credential[2048];
    char port[16];
    int pop = strncmp(account->protocol, "pop3", 4) == 0;
    int plain = account->protocol[strlen(account->protocol) - 1] != 's';
    int n;

    if (host_is_good(account->host) == 0 || strlen(mailbox) > MAILBOX_MAX ||
        (account->port[0] != '\0' &&
         strspn(account->port, "0123456789") != strlen(account->port))) {
        return 1;
    }
    if (encode_path(mailbox, encoded, sizeof encoded) != 0) {
        return 1;
    }
    snprintf(port, sizeof port, "%s%s", account->port[0] != '\0' ? ":" : "",
             account->port);
    if (pop != 0) {
        if (number > 0) {
            n = snprintf(url, sizeof url, "%s://%s%s/%ld", account->protocol,
                         account->host, port, number);
        } else {
            n = snprintf(url, sizeof url, "%s://%s%s/", account->protocol,
                         account->host, port);
        }
    } else if (number > 0) {
        n = snprintf(url, sizeof url, "%s://%s%s/%s;MAILINDEX=%ld",
                     account->protocol, account->host, port, encoded, number);
    } else {
        n = snprintf(url, sizeof url, "%s://%s%s/%s", account->protocol,
                     account->host, port, encoded);
    }
    if (n < 0 || conv_size(n) >= sizeof url ||
        url_config_quote(url, quoted_url, sizeof quoted_url) != 0) {
        return 1;
    }
    if (account->token[0] != '\0') {
        if (url_config_quote(account->user, quoted_user,
                             sizeof quoted_user) != 0 ||
            url_config_quote(account->token, quoted_credential,
                             sizeof quoted_credential) != 0) {
            return 1;
        }
        n = snprintf(config, size, "url = %s\nuser = %s\noauth2-bearer = %s\n",
                     quoted_url, quoted_user, quoted_credential);
    } else {
        n = snprintf(credential, sizeof credential, "%s:%s", account->user,
                     account->password);
        if (n < 0 || conv_size(n) >= sizeof credential ||
            url_config_quote(credential, quoted_credential,
                             sizeof quoted_credential) != 0) {
            memset(credential, 0, sizeof credential);

            return 1;
        }
        memset(credential, 0, sizeof credential);
        n = snprintf(config, size, "url = %s\nuser = %s\n", quoted_url,
                     quoted_credential);
    }
    if (n < 0 || conv_size(n) >= size) {
        return 1;
    }
    n += snprintf(config + n, size - conv_size(n),
                  "silent\nshow-error\nfail\nconnect-timeout = 30\n"
                  "max-time = 300\n%s",
                  plain != 0 && strcmp(account->tls, "none") != 0 ?
                  "ssl-reqd\n" : "");
    if (conv_size(n) >= size) {
        return 1;
    }
    if (number == 0 && pop == 0 && mailbox[0] != '\0') {
        n += snprintf(config + n, size - conv_size(n),
                      "request = \"FETCH 1:* (FLAGS ENVELOPE)\"\n");
        if (conv_size(n) >= size) {
            return 1;
        }
    }

    return 0;
}


/* The start of a mail job, which both calls share. */
static int
start(struct net *net, enum net_kind kind, const char *directory,
      const char *name, const char *mailbox, long number, char *message,
      size_t size)
{
    struct mail_account account;
    char config[MAIL_CONFIG];
    char label[NET_LABEL];
    int result;

    message[0] = '\0';
    if (mail_load_account(directory, name, &account, message, size) != 0) {
        return 1;
    }
    if (mail_curl_config(&account, mailbox, number, config,
                         sizeof config) != 0) {
        memset(&account, 0, sizeof account);
        memset(config, 0, sizeof config);
        snprintf(message, size, "The mailbox or the account settings are "
                 "not usable.");

        return 1;
    }
    if (number > 0) {
        snprintf(label, sizeof label, "mail %s %s message %ld", name,
                 mailbox, number);
    } else {
        snprintf(label, sizeof label, "mail %s %s", name, mailbox);
    }
    result = url_run_curl(net, kind, label, config, message, size);
    memset(&account, 0, sizeof account);
    memset(config, 0, sizeof config);

    return result;
}


int
mail_list(struct net *net, const char *directory, const char *name,
          const char *mailbox, char *message, size_t size)
{
    return start(net, NET_MAIL_LIST, directory, name, mailbox, 0, message,
                 size);
}


int
mail_fetch(struct net *net, const char *directory, const char *name,
           const char *mailbox, long number, char *message, size_t size)
{
    if (number < 1) {
        snprintf(message, size, "Messages are numbered from 1.");

        return 1;
    }

    return start(net, NET_MAIL_FETCH, directory, name, mailbox, number,
                 message, size);
}
