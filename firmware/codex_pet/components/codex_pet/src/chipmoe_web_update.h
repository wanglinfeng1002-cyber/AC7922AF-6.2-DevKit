#pragma once
#include "cJSON.h"
const char *chipmoe_web_build(void);
#include <stdbool.h>
bool web_abort(void);
void web_command(const char *cmd, const cJSON *root);
void chipmoe_web_reply(const char *line, unsigned len);
