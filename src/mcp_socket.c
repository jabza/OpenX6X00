/*
 *  SPDX-License-Identifier: LGPL-2.1-or-later
 *
 *  OpenX6X00 - The MCP server's questions on the configurator's socket (mcp_socket.h).
 */

#include "mcp_socket.h"

#include "mcp_ear.h"
#include "mcp_info.h"
#include "mcp_radio.h"
#include "remote_server.h"
#include "scheduler.h"

#include <stdlib.h>
#include <string.h>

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
    if (!strcmp(j->cmd, "rx_get") || !strcmp(j->cmd, "rx_set"))
        j->reply = mcp_radio_state();
    else if (!strcmp(j->cmd, "rx_broadcasts"))
        j->reply = mcp_radio_broadcasts(j->req, &j->error);
    else if (!strcmp(j->cmd, "rx_spots"))
        j->reply = mcp_radio_spots(j->req);
    else if (!strcmp(j->cmd, "rx_ft8"))
        j->reply = mcp_radio_ft8(j->req);
    else if (!strcmp(j->cmd, "rx_ear"))
        j->reply = mcp_ear_request(j->req, &j->error);
}

/* The pair code of the browser remote for the Claude page: shown, or the one typed there looked at */
static cJSON *pair(const cJSON *req, const char **err) {
    const cJSON *code = cJSON_GetObjectItemCaseSensitive(req, "code"), *who = cJSON_GetObjectItemCaseSensitive(req, "who");
    cJSON       *r;

    if (code) {
        if (!cJSON_IsString(code) || strlen(code->valuestring) != 6)
            *err = "The code has six digits";
        else if (!remote_server_pair_check(code->valuestring, cJSON_IsString(who) ? who->valuestring : "Claude page"))
            *err = "Wrong or expired code";
        if (*err) return NULL;
    }
    if (!(r = cJSON_CreateObject())) return NULL;
    cJSON_AddStringToObject(r, "t", code ? "ok" : "mcp_pair");
    if (!code) cJSON_AddNumberToObject(r, "wait", remote_server_pair_show());
    return r;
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
        j.reply = mcp_radio_spectrum(&j.error);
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
