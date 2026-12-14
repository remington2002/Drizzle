#pragma once
#include <stddef.h>
#include "esp_err.h"
typedef unsigned int nvs_handle_t;
#define NVS_READONLY  0
#define NVS_READWRITE 1
esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *out);
void nvs_close(nvs_handle_t h);
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *len);
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *in, size_t len);
esp_err_t nvs_commit(nvs_handle_t h);
