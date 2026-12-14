#include "esp_err.h"

const char *esp_err_to_name(int err)
{
    switch (err) {
        case ESP_OK:                  return "ESP_OK";
        case ESP_ERR_NOT_FOUND:       return "ESP_ERR_NOT_FOUND";
        case ESP_ERR_INVALID_CRC:     return "ESP_ERR_INVALID_CRC";
        case ESP_ERR_INVALID_RESPONSE:return "ESP_ERR_INVALID_RESPONSE";
        case ESP_ERR_INVALID_STATE:   return "ESP_ERR_INVALID_STATE";
        case ESP_ERR_INVALID_ARG:     return "ESP_ERR_INVALID_ARG";
        case ESP_ERR_INVALID_VERSION: return "ESP_ERR_INVALID_VERSION";
        case ESP_FAIL:                return "ESP_FAIL";
        default:                      return "ESP_ERR_UNKNOWN";
    }
}
