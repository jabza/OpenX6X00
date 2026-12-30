/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - The MCP server's questions on the configurator's socket (mcp_socket.h).
 */

#include "mcp_socket.h"

#include "board.h"
#include "mcp_ear.h"
#include "mcp_icon.h"
#include "mcp_info.h"
#include "mcp_radio.h"
#include "msg.h"
#include "remote_server.h"
#include "scheduler.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    const char  *cmd;
    const cJSON *req;
    cJSON       *reply;
    const char  *error;
} job_t;

/* LVGL thread */
static void answer(void *arg) {
    job_t *j = arg;

    if (!strcmp(j->cmd, "rx_set") && (j->error = mcp_radio_set(j->req))) return;
    if (!strcmp(j->cmd, "rx_say") && (j->error = mcp_icon_say(j->req))) return;
    if (!strcmp(j->cmd, "rx_done")) mcp_radio_done();
    if (!strcmp(j->cmd, "rx_get") || !strcmp(j->cmd, "rx_set") || !strcmp(j->cmd, "rx_done") ||
        !strcmp(j->cmd, "rx_say"))
        j->reply = mcp_radio_state();
    else if (!strcmp(j->cmd, "rx_broadcasts"))
        j->reply = mcp_radio_broadcasts(j->req, &j->error);
    else if (!strcmp(j->cmd, "rx_spots"))
        j->reply = mcp_radio_spots(j->req);
    else if (!strcmp(j->cmd, "rx_ft8"))
        j->reply = mcp_radio_ft8(j->req);
    else if (!strcmp(j->cmd, "rx_client")) {
        mcp_icon_client(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j->req, "on")));
        if ((j->reply = cJSON_CreateObject())) cJSON_AddStringToObject(j->reply, "t", "ok");
    } else if (!strcmp(j->cmd, "rx_ear"))
        j->reply = mcp_ear_request(j->req, &j->error);
}

/* The pair code of the browser remote for the MCP page: shown, or the one typed there looked at */
static cJSON *pair(const cJSON *req, const char **err) {
    const cJSON *code = cJSON_GetObjectItemCaseSensitive(req, "code"), *who = cJSON_GetObjectItemCaseSensitive(req, "who");
    cJSON       *r;

    if (code) {
        if (!cJSON_IsString(code) || strlen(code->valuestring) != 6)
            *err = "The code has six digits";
        else if (!remote_server_pair_check(code->valuestring, cJSON_IsString(who) ? who->valuestring : "MCP page"))
            *err = "Wrong or expired code";
        if (*err) return NULL;
    }
    if (!(r = cJSON_CreateObject())) return NULL;
    cJSON_AddStringToObject(r, "t", code ? "ok" : "mcp_pair");
    if (!code) cJSON_AddNumberToObject(r, "wait", remote_server_pair_show());
    return r;
}

#define CONF BOARD_DATA "/mcp.json"      /* the web server's (mcp_server.py), which looks at it for every request */

static char *conf_text(void) {
    FILE *f    = fopen(CONF, "r");
    char *text = f ? calloc(1, 65536) : NULL;

    if (text && !fread(text, 1, 65535, f)) text[0] = '\0';
    if (f) fclose(f);
    return text;
}

bool mcp_socket_on(void) {
    static struct stat was;     /* read again only when it is another one */
    static bool        on;
    struct stat        st = {0};

    if (stat(CONF, &st)) on = false;
    else if (st.st_ino != was.st_ino || st.st_mtim.tv_sec != was.st_mtim.tv_sec || st.st_mtim.tv_nsec != was.st_mtim.tv_nsec) {
        char  *text = conf_text();
        cJSON *conf = text ? cJSON_Parse(text) : NULL;

        on = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(conf, "enabled"));
        cJSON_Delete(conf);
        free(text);
    }
    was = st;
    return on;
}

/* Another file in its place, as the web server does it: whoever reads it has the old one or the new one, whole */
static bool conf_put(const char *text) {
    int  fd = open(CONF ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    bool ok = fd >= 0 && write(fd, text, strlen(text)) == (ssize_t)strlen(text) && !fsync(fd);

    if (fd >= 0) close(fd);
    return ok && !rename(CONF ".tmp", CONF);
}

/* off: turned off, whatever it was; else the other way */
static void turn(bool off) {
    char  *text    = conf_text();
    cJSON *conf    = text ? cJSON_Parse(text) : NULL;
    cJSON *enabled = cJSON_GetObjectItemCaseSensitive(conf, "enabled");
    bool   on      = !off && !cJSON_IsTrue(enabled);

    free(text);
    text = NULL;
    if (!cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(conf, "clients")) || !enabled) {
        msg_update_text_fmt("MCP: nothing is connected yet, see Remote > MCP on the web page");
        cJSON_Delete(conf);
        return;
    }
    if (!on) {                  /* at once, and whatever becomes of the file */
        mcp_ear_end("MCP was turned off on the radio");
        mcp_icon_client(false);
    }
    cJSON_ReplaceItemInObjectCaseSensitive(conf, "enabled", cJSON_CreateBool(on));
    text = cJSON_Print(conf);
    if (text && conf_put(text)) msg_update_text_fmt(on ? "MCP on" : "MCP off");
    else msg_update_text_fmt("MCP: not saved, no room on the card?");
    free(text);
    cJSON_Delete(conf);
}

void mcp_socket_switch(void) {
    turn(false);
}

void mcp_socket_off(void) {
    turn(true);
}

bool mcp_socket_is(const char *cmd) {
    return !strncmp(cmd, "rx_", 3) || !strcmp(cmd, "mcp_pair");
}

char *mcp_socket_answer(const char *cmd, const cJSON *req, const char **err) {
    job_t j    = {.cmd = cmd, .req = req};
    char *text = NULL, *line;

    if (!strcmp(cmd, "mcp_pair"))
        j.reply = pair(req, &j.error);
    else if (!strcmp(cmd, "rx_spectrum"))       /* it copies the bins on this thread */
        j.reply = mcp_radio_spectrum(req, &j.error);
    else if (!strncmp(cmd, "rx_info_", 8))
        j.reply = mcp_info_answer(cmd, req, &j.error);
    else if (!scheduler_call(answer, &j))
        j.error = "Busy, try again";
    if (j.reply) text = cJSON_PrintUnformatted(j.reply);
    cJSON_Delete(j.reply);
    if (text && (line = realloc(text, strlen(text) + 2))) return strcat(line, "\n");
    free(text);
    *err = j.error ? j.error : "Unknown command";
    return NULL;
}
