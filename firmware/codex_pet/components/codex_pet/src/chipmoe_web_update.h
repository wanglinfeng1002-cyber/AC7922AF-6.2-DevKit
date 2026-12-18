#pragma once
#include "cJSON.h"
const char *chipmoe_web_build(void);
#include <stdbool.h>
bool web_abort(void);
bool chipmoe_web_staging(void);
bool chipmoe_web_installing(void);
void chipmoe_web_forget(void);
void chipmoe_web_send_ack(int id, const char *err);
void web_command(const char *cmd, const cJSON *root);
void chipmoe_web_reply(const char *line, unsigned len);
