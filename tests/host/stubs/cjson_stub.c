/* Implementation minimale de cJSON pour les tests host.
 * JSON plat uniquement : {"cle": nombre, ...}. Suffit a config.c. */
#include "cJSON.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static cJSON *nouveau(int type)
{
    cJSON *i = (cJSON *)calloc(1, sizeof(cJSON));
    if (i) i->type = type;
    return i;
}

cJSON *cJSON_CreateObject(void) { return nouveau(0); }

void cJSON_Delete(cJSON *item)
{
    while (item) {
        cJSON *n = item->next;
        free(item->string);
        free(item->valuestring);
        cJSON_Delete(item->child);
        free(item);
        item = n;
    }
}

cJSON *cJSON_AddNumberToObject(cJSON *object, const char *name, double number)
{
    if (!object || !name) return NULL;
    cJSON *i = nouveau(cJSON_Number);
    if (!i) return NULL;
    i->valueint = (int)number;
    i->valuedouble = number;
    i->string = strdup(name);
    if (!object->child) {
        object->child = i;
    } else {
        cJSON *last = object->child;
        while (last->next) last = last->next;
        last->next = i;
        i->prev = last;
    }
    return i;
}

char *cJSON_PrintUnformatted(const cJSON *item)
{
    if (!item) return NULL;
    size_t cap = 256, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    out[len++] = '{';
    for (const cJSON *c = item->child; c; c = c->next) {
        if (c != item->child) out[len++] = ',';
        int n = snprintf(out + len, cap - len, "\"%s\":%d", c->string, c->valueint);
        len += (size_t)n;
        if (len + 64 > cap) {
            cap *= 2;
            char *p = (char *)realloc(out, cap);
            if (!p) { free(out); return NULL; }
            out = p;
        }
    }
    if (len + 2 > cap) {
        char *p = (char *)realloc(out, len + 2);
        if (!p) { free(out); return NULL; }
        out = p;
    }
    out[len++] = '}';
    out[len] = 0;
    return out;
}

void cJSON_free(void *object) { free(object); }

int cJSON_IsNumber(const cJSON *object)
{
    return object && object->type == cJSON_Number;
}

cJSON *cJSON_ParseWithLength(const char *value, size_t buffer_length)
{
    if (!value || buffer_length == 0) return NULL;
    /* Verification grossiere : doit commencer par { et finir par } */
    size_t i = 0;
    while (i < buffer_length && (value[i] == ' ' || value[i] == '\n' || value[i] == '\t')) i++;
    if (i >= buffer_length || value[i] != '{') return NULL;
    size_t end = buffer_length;
    while (end > 0 && (value[end-1] == '\n' || value[end-1] == '\r' ||
                       value[end-1] == ' ' || value[end-1] == '\t' ||
                       value[end-1] == 0)) end--;
    if (end == 0 || value[end-1] != '}') return NULL;

    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;

    const char *p = value + i + 1;
    const char *lim = value + end - 1;
    while (p < lim) {
        while (p < lim && (*p == ' ' || *p == ',' || *p == '\n' || *p == '\t')) p++;
        if (p >= lim || *p != '"') break;
        const char *k0 = ++p;
        while (p < lim && *p != '"') p++;
        if (p >= lim) { cJSON_Delete(root); return NULL; }
        size_t klen = (size_t)(p - k0);
        p++;
        while (p < lim && (*p == ' ' || *p == ':')) p++;
        if (p >= lim) { cJSON_Delete(root); return NULL; }
        const char *v0 = p;
        if (*p == '-') p++;
        while (p < lim && *p >= '0' && *p <= '9') p++;
        if (p == v0 || (p == v0 + 1 && *v0 == '-')) { cJSON_Delete(root); return NULL; }
        double val = strtod(v0, NULL);

        cJSON *i2 = nouveau(cJSON_Number);
        if (!i2) { cJSON_Delete(root); return NULL; }
        i2->valueint = (int)val;
        i2->valuedouble = val;
        i2->string = (char *)malloc(klen + 1);
        if (!i2->string) { free(i2); cJSON_Delete(root); return NULL; }
        memcpy(i2->string, k0, klen);
        i2->string[klen] = 0;

        if (!root->child) root->child = i2;
        else {
            cJSON *last = root->child;
            while (last->next) last = last->next;
            last->next = i2;
            i2->prev = last;
        }
    }
    return root;
}

cJSON *cJSON_GetObjectItemCaseSensitive(const cJSON *object, const char *string)
{
    if (!object || !string) return NULL;
    for (const cJSON *c = object->child; c; c = c->next) {
        if (c->string && strcmp(c->string, string) == 0) return (cJSON *)c;
    }
    return NULL;
}
