#pragma once
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SKSE_JSON_NULL = 0,
    SKSE_JSON_BOOL,
    SKSE_JSON_INT,
    SKSE_JSON_FLOAT,
    SKSE_JSON_STRING,
    SKSE_JSON_ARRAY,
    SKSE_JSON_OBJECT,
} SKSEJsonType;

typedef struct SKSEJson SKSEJson;

SKSEJson *skse_json_null(void);
SKSEJson *skse_json_bool(int b);
SKSEJson *skse_json_int(int64_t v);
SKSEJson *skse_json_float(double v);
SKSEJson *skse_json_str(const char *s);
SKSEJson *skse_json_array(void);
SKSEJson *skse_json_object(void);

void      skse_json_free(SKSEJson *v);
SKSEJson *skse_json_clone(const SKSEJson *v);

SKSEJsonType skse_json_type(const SKSEJson *v);
int          skse_json_as_bool(const SKSEJson *v, int def);
int64_t      skse_json_as_int(const SKSEJson *v, int64_t def);
double       skse_json_as_float(const SKSEJson *v, double def);
const char  *skse_json_as_str(const SKSEJson *v, const char *def);

// Array operations (push/insert/set transfer ownership of child on success)
size_t    skse_json_arr_len(const SKSEJson *arr);
SKSEJson *skse_json_arr_get(const SKSEJson *arr, size_t idx);
int       skse_json_arr_push(SKSEJson *arr, SKSEJson *child);
int       skse_json_arr_insert(SKSEJson *arr, size_t idx, SKSEJson *child);
int       skse_json_arr_set(SKSEJson *arr, size_t idx, SKSEJson *child);
int       skse_json_arr_remove(SKSEJson *arr, size_t idx);
void      skse_json_arr_clear(SKSEJson *arr);

// Object operations (set transfers ownership of val on success)
size_t      skse_json_obj_len(const SKSEJson *obj);
const char *skse_json_obj_key_at(const SKSEJson *obj, size_t idx);
SKSEJson   *skse_json_obj_val_at(const SKSEJson *obj, size_t idx);
SKSEJson   *skse_json_obj_get(const SKSEJson *obj, const char *key, int case_insensitive);
int         skse_json_obj_set(SKSEJson *obj, const char *key, SKSEJson *val, int case_insensitive);
int         skse_json_obj_remove(SKSEJson *obj, const char *key, int case_insensitive);
void        skse_json_obj_clear(SKSEJson *obj);

// RFC-8259 parser & serializer (caller free()s string returned by stringify)
SKSEJson *skse_json_parse(const char *src, char *err_buf, size_t err_sz);
char     *skse_json_stringify(const SKSEJson *v, int pretty);

// Host filesystem helpers shared across plugins & cosave
const char *skse_host_game_root(void);
void        skse_host_user_docs_dir(char *out, size_t out_sz);
int         skse_host_mkdir_p(const char *dir_path);
int         skse_host_mkdir_parent(const char *file_path);
int         skse_host_write_file_atomic(const char *path, const void *data, size_t len);
char       *skse_host_read_file_text(const char *path, size_t *out_len);
SKSEJson   *skse_json_load_file(const char *path, char *err_buf, size_t err_sz);
int         skse_json_save_file(const char *path, const SKSEJson *root, int pretty);
int         skse_sanitize_rel_path(const char *in, char *out, size_t out_sz);
