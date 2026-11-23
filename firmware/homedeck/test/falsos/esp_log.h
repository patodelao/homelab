#pragma once
#include <stdio.h>
#define ESP_LOGI(tag, fmt, ...) printf("    [I %s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) printf("    [W %s] " fmt "\n", tag, ##__VA_ARGS__)
#define ESP_LOGE ESP_LOGW
#define ESP_LOGD(...) ((void)0)
