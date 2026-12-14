#pragma once
#include <stddef.h>

typedef struct cJSON {
    struct cJSON *next;
    struct cJSON *prev;
    struct cJSON *child;
    int type;
    char *valuestring;
    int valueint;
    double valuedouble;
    char *string;
} cJSON;

typedef struct {
    const char *content;
    const char **strings;
    int count;
} cJSON_Hooks_dummy;

#define cJSON_Number 4

cJSON *cJSON_CreateObject(void);
void cJSON_Delete(cJSON *item);
cJSON *cJSON_AddNumberToObject(cJSON *object, const char *name, double number);
char *cJSON_PrintUnformatted(const cJSON *item);
void cJSON_free(void *object);
cJSON *cJSON_ParseWithLength(const char *value, size_t buffer_length);
cJSON *cJSON_GetObjectItemCaseSensitive(const cJSON *object, const char *string);
int cJSON_IsNumber(const cJSON *object);
