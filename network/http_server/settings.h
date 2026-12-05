#pragma once

#include "global.h"
#include "api/settings_api.h"

ErrCode get_settings_json(char *buf, uint32_t buf_size);
// Parses settings from JSON, validates and applies them. Nothing is changed on error.
ErrCode set_settings_json(const char *json);
// Reads an unsigned integer value of "key" from a flat JSON object
ErrCode json_get_uint(const char *json, const char *key, uint32_t max, uint32_t *out);
