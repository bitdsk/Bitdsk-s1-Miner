#include "http_server.h"
#include "cJSON.h"
#include "esp_chip_info.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "global_state.h"
#include "nvs_config.h"
#include <fcntl.h>
#include <string.h>
#include <sys/param.h>

#include "dns_server.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_wifi.h"
#include "lwip/err.h"
#include "lwip/inet.h"
#include "lwip/lwip_napt.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "lwip/sys.h"

#include "cyd_backlight.h" // 确保能调用 cyd_backlight_set

static const char * TAG = "BitDsk_HttpServer";

static BitDskGlobalState * GLOBAL_STATE;
static httpd_handle_t server = NULL;

static int fd = -1;

#define REST_CHECK(a, str, goto_tag, ...)                                                                                          \
    do {                                                                                                                           \
        if (!(a)) {                                                                                                                \
            ESP_LOGE(TAG, "%s(%d): " str, __FUNCTION__, __LINE__, ##__VA_ARGS__);                                                  \
            goto goto_tag;                                                                                                         \
        }                                                                                                                          \
    } while (0)

#define FILE_PATH_MAX (15 + 128)
#define SCRATCH_BUFSIZE (10240)

typedef struct rest_server_context
{
    char base_path[16];
    char scratch[SCRATCH_BUFSIZE];
} rest_server_context_t;

#define CHECK_FILE_EXTENSION(filename, ext) (strcasecmp(&filename[strlen(filename) - strlen(ext)], ext) == 0)

esp_err_t init_fs(void){

    return ESP_OK;
}

/* Function for stopping the webserver */
void stop_webserver(httpd_handle_t server)
{
    if (server) {
        /* Stop the httpd server */
        httpd_stop(server);
    }
}

/* Set HTTP response content type according to file extension */
static esp_err_t set_content_type_from_file(httpd_req_t * req, const char * filepath)
{
    const char * type = "text/plain";
    if (CHECK_FILE_EXTENSION(filepath, ".html")) {
        type = "text/html";
    } else if (CHECK_FILE_EXTENSION(filepath, ".js")) {
        type = "application/javascript";
    } else if (CHECK_FILE_EXTENSION(filepath, ".css")) {
        type = "text/css";
    } else if (CHECK_FILE_EXTENSION(filepath, ".png")) {
        type = "image/png";
    } else if (CHECK_FILE_EXTENSION(filepath, ".jpg")) {
        type = "image/jpeg";
    } else if (CHECK_FILE_EXTENSION(filepath, ".ico")) {
        type = "image/x-icon";
    } else if (CHECK_FILE_EXTENSION(filepath, ".svg")) {
        type = "text/xml";
    } else if (CHECK_FILE_EXTENSION(filepath, ".ttf")) {
        type = "application/x-font-ttf";
    } else if (CHECK_FILE_EXTENSION(filepath, ".txt")) {
        type = "text/plain";
    }
    return httpd_resp_set_type(req, type);
}
static esp_err_t set_cors_headers(httpd_req_t * req)
{

    return httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*") == ESP_OK &&
                   httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, PUT, PATCH, DELETE, OPTIONS") == ESP_OK &&
                   httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type") == ESP_OK
               ? ESP_OK
               : ESP_FAIL;
}

/* Send HTTP response with the contents of the requested file */
static esp_err_t rest_common_get_handler(httpd_req_t * req){

    if (strstr(req->uri, ".map") != NULL) {
        // 使用 ESP_FAIL 会强制关闭这个连接，这是释放 Socket 最快的方法
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, NULL);
        return ESP_OK;
    }

    char filepath[FILE_PATH_MAX];
    uint8_t filePathLength = sizeof(filepath);

    rest_server_context_t * rest_context = (rest_server_context_t *) req->user_ctx;

    // 把 base_path复制给 filepath
    strlcpy(filepath, rest_context->base_path, filePathLength);

    if (req->uri[strlen(req->uri) - 1] == '/') {
        //判断req->uri 最后一位是 / 则应 附加 base_path/index.html
        strlcat(filepath, "/index.html", filePathLength);
    } else {
        //判断req->uri 最后一位不是 / 则应 附加 base_path/req->uri
        strlcat(filepath, req->uri, filePathLength);
    }

    // 根据后缀发送响应头  例如httpd_resp_set_type(req, "text/html");
    set_content_type_from_file(req, filepath);

    size_t index_html_gz_len;

    if(strcasecmp(req->uri, "/favicon.ico") ==0 ){
        extern const unsigned char index_html_gz_start3[] asm("_binary_favicon_ico_gz_start");
        extern const unsigned char index_html_gz_end3[]   asm("_binary_favicon_ico_gz_end");
        index_html_gz_len = index_html_gz_end3 - index_html_gz_start3;

        httpd_resp_set_hdr(req, "Cache-Control", "max-age=2592000");
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        httpd_resp_send(req, (const char *)index_html_gz_start3, index_html_gz_len);
        return ESP_OK;
    }

    if(strcasecmp(req->uri, "/group.html") ==0 ){
        extern const unsigned char group_html_gz_start[] asm("_binary_group_html_gz_start");
        extern const unsigned char group_html_gz_end[]   asm("_binary_group_html_gz_end");
        index_html_gz_len = group_html_gz_end - group_html_gz_start;

        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        httpd_resp_send(req, (const char *)group_html_gz_start, index_html_gz_len);
        return ESP_OK;
    }
    if((req->uri[strlen(req->uri) - 1] == '/')  || (strcasecmp(req->uri, "/index.html") ==0)){
        if (GLOBAL_STATE->is_ap_mode==false) {
            //正常后台
            extern const unsigned char index_html_gz_start5[] asm("_binary_index_html_gz_start");
            extern const unsigned char index_html_gz_end5[]   asm("_binary_index_html_gz_end");
            index_html_gz_len = index_html_gz_end5 - index_html_gz_start5;

            httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
            httpd_resp_send(req, (const char *)index_html_gz_start5, index_html_gz_len);
            return ESP_OK;
        }else{
            //ap模式下 显示设置wifi界面
            extern const unsigned char setupwifi_html_gz_start5[] asm("_binary_wifi_setup_html_gz_start");
            extern const unsigned char setupwifi_html_gz_end5[]   asm("_binary_wifi_setup_html_gz_end");
            index_html_gz_len = setupwifi_html_gz_end5 - setupwifi_html_gz_start5;

            httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
            httpd_resp_send(req, (const char *)setupwifi_html_gz_start5, index_html_gz_len);
            return ESP_OK;
        }

    }
    if(strcasecmp(req->uri, "/log.html") ==0 ){
        extern const unsigned char log_html_gz_start[] asm("_binary_log_html_gz_start");
        extern const unsigned char log_html_gz_end[]   asm("_binary_log_html_gz_end");
        index_html_gz_len = log_html_gz_end - log_html_gz_start;

        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        httpd_resp_send(req, (const char *)log_html_gz_start, index_html_gz_len);
        return ESP_OK;
    }
    if(strcasecmp(req->uri, "/setall.html") ==0 ){
        extern const unsigned char setall_html_gz_start[] asm("_binary_setall_html_gz_start");
        extern const unsigned char setall_html_gz_end[]   asm("_binary_setall_html_gz_end");
        index_html_gz_len = setall_html_gz_end - setall_html_gz_start;

        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        httpd_resp_send(req, (const char *)setall_html_gz_start, index_html_gz_len);
        return ESP_OK;
    }
    if(strcasecmp(req->uri, "/setting.html") ==0 ){
        extern const unsigned char setting_html_gz_start[] asm("_binary_setting_html_gz_start");
        extern const unsigned char setting_html_gz_end[]   asm("_binary_setting_html_gz_end");
        index_html_gz_len = setting_html_gz_end - setting_html_gz_start;

        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        httpd_resp_send(req, (const char *)setting_html_gz_start, index_html_gz_len);
        return ESP_OK;
    }
    if(strcasecmp(req->uri, "/upgrade.html") ==0 ){
        extern const unsigned char upgrade_html_gz_start[] asm("_binary_upgrade_html_gz_start");
        extern const unsigned char upgrade_html_gz_end[]   asm("_binary_upgrade_html_gz_end");
        index_html_gz_len = upgrade_html_gz_end - upgrade_html_gz_start;

        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        httpd_resp_send(req, (const char *)upgrade_html_gz_start, index_html_gz_len);
        return ESP_OK;
    }

    if(strcasecmp(req->uri, "/js/bootstrap.bundle.min.js") ==0 ){
        extern const unsigned char bootstrap_bundle_gz_start[] asm("_binary_bootstrap_bundle_min_js_gz_start");
        extern const unsigned char bootstrap_bundle_gz_end[]   asm("_binary_bootstrap_bundle_min_js_gz_end");
        index_html_gz_len = bootstrap_bundle_gz_end - bootstrap_bundle_gz_start;

        httpd_resp_set_hdr(req, "Cache-Control", "max-age=2592000");
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        httpd_resp_send(req, (const char *)bootstrap_bundle_gz_start, index_html_gz_len);
        return ESP_OK;
    }
    if(strcasecmp(req->uri, "/js/echarts.min.js") ==0 ){
        extern const unsigned char echarts_gz_start[] asm("_binary_echarts_min_js_gz_start");
        extern const unsigned char echarts_gz_end[]   asm("_binary_echarts_min_js_gz_end");
        index_html_gz_len = echarts_gz_end - echarts_gz_start;

        httpd_resp_set_hdr(req, "Cache-Control", "max-age=2592000");
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        httpd_resp_send(req, (const char *)echarts_gz_start, index_html_gz_len);
        return ESP_OK;
    }
    if(strcasecmp(req->uri, "/js/jquery.min.js") ==0 ){
        extern const unsigned char jquery_gz_start[] asm("_binary_jquery_min_js_gz_start");
        extern const unsigned char jquery_gz_end[]   asm("_binary_jquery_min_js_gz_end");
        index_html_gz_len = jquery_gz_end - jquery_gz_start;

        httpd_resp_set_hdr(req, "Cache-Control", "max-age=2592000");
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        httpd_resp_send(req, (const char *)jquery_gz_start, index_html_gz_len);
        return ESP_OK;
    }

    if(strcasecmp(req->uri, "/css/bootstrap.min.css") ==0 ){
        extern const unsigned char bootstrap_gz_start[] asm("_binary_bootstrap_min_css_gz_start");
        extern const unsigned char bootstrap_gz_end[]   asm("_binary_bootstrap_min_css_gz_end");
        index_html_gz_len = bootstrap_gz_end - bootstrap_gz_start;

        httpd_resp_set_hdr(req, "Cache-Control", "max-age=2592000");
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        httpd_resp_send(req, (const char *)bootstrap_gz_start, index_html_gz_len);
        return ESP_OK;
    }

    // 如果运行到这里，说明 stat 没有找到对应的文件
    if (GLOBAL_STATE->is_ap_mode) {
        // 【关键】：只有当用户访问的不是首页时，才进行 302 跳转
        // 这样可以确保：访问 /index.html 时走上面的发送逻辑，访问其他随机网址时才跳转
        if (strcmp(req->uri, "/") != 0 && strcmp(req->uri, "/index.html") != 0) {
            ESP_LOGI(TAG, "Captive Portal: Redirecting %s to /index.html", req->uri);
            httpd_resp_set_status(req, "302 Temporary Redirect");
            httpd_resp_set_hdr(req, "Location", "/index.html");
            httpd_resp_send(req, "Redirect to home page", HTTPD_RESP_USE_STRLEN);
            return ESP_OK;
        }
    }

    httpd_resp_send_404(req);
    ESP_LOGW(TAG, "File not found, sent 404: %s", req->uri);

    return ESP_OK;

}

static esp_err_t del_all_swarm(httpd_req_t * req){
    ESP_LOGI(TAG, "del all swarm");

    // Send HTTP response before restarting
    const char * resp_str = "System will del all swarm.";
    httpd_resp_send(req, resp_str, HTTPD_RESP_USE_STRLEN);

    // Delay to ensure the response is sent
    vTaskDelay(1000 / portTICK_PERIOD_MS);

    nvs_config_set_string(NVS_CONFIG_SWARM, "");

    // This return statement will never be reached, but it's good practice to include it
    return ESP_OK;
}
static esp_err_t PATCH_update_swarm(httpd_req_t * req)
{
    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    int total_len = req->content_len;
    int cur_len = 0;
    char * buf = ((rest_server_context_t *) (req->user_ctx))->scratch;
    int received = 0;
    if (total_len >= SCRATCH_BUFSIZE) {
        /* Respond with 500 Internal Server Error */
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "content too long");
        return ESP_FAIL;
    }
    while (cur_len < total_len) {
        received = httpd_req_recv(req, buf + cur_len, total_len);
        if (received <= 0) {
            /* Respond with 500 Internal Server Error */
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to post control value");
            return ESP_FAIL;
        }
        cur_len += received;
        vTaskDelay(1);
    }
    buf[total_len] = '\0';

    nvs_config_set_string(NVS_CONFIG_SWARM, buf);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

static esp_err_t handle_options_request(httpd_req_t * req)
{
    // Set CORS headers for OPTIONS request
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    // Send a blank response for OPTIONS request
    httpd_resp_send(req, NULL, 0);

    return ESP_OK;
}

static esp_err_t PATCH_update_settings(httpd_req_t * req){
    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    int total_len = req->content_len;
    int cur_len = 0;
    char * buf = ((rest_server_context_t *) (req->user_ctx))->scratch;
    int received = 0;
    if (total_len >= SCRATCH_BUFSIZE) {
        /* Respond with 500 Internal Server Error */
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "content too long");
        return ESP_FAIL;
    }
    while (cur_len < total_len) {
        received = httpd_req_recv(req, buf + cur_len, total_len);
        if (received <= 0) {
            /* Respond with 500 Internal Server Error */
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to post control value");
            return ESP_FAIL;
        }
        cur_len += received;
        vTaskDelay(1);
    }
    buf[total_len] = '\0';

    cJSON * root = cJSON_Parse(buf);
    cJSON * item;
    if ((item = cJSON_GetObjectItem(root, "stratumURL")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_STRATUM_URL, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "stratumUser")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_STRATUM_USER, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "stratumPassword")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_STRATUM_PASS, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "stratumPort")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_STRATUM_PORT, item->valueint);
    }
    if ((item = cJSON_GetObjectItem(root, "ssid")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_WIFI_SSID, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "wifiPass")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_WIFI_PASS, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "hostname")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_HOSTNAME, item->valuestring);
    }

    if ((item = cJSON_GetObjectItem(root, "invertscreen")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_INVERT_SCREEN, item->valueint);
    }

    if ((item = cJSON_GetObjectItem(root, "staticipopen")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_STATIC_IP_OPEN, item->valueint);
    }
    if ((item = cJSON_GetObjectItem(root, "staticip")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_STATIC_IP, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "staticnetmask")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_STATIC_NETMASK, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "staticopengw")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_STATIC_GW, item->valuestring);
    }

    //重置citycode  jingweidu
    if ((item = cJSON_GetObjectItem(root, "jingweidu")) != NULL) {
        char * oldjingweidu = nvs_config_get_string(NVS_CONFIG_JINGWEIDU, "");
        if(strcmp(item->valuestring, oldjingweidu) == 0){

        }else{
            nvs_config_set_string(NVS_CONFIG_CITY_CODE, "x");
            nvs_config_set_string(NVS_CONFIG_JINGWEIDU, item->valuestring);
        }

        free(oldjingweidu);
        oldjingweidu=NULL;
    }
//dns
    if ((item = cJSON_GetObjectItem(root, "dnsmain")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_DNS_MAIN, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "dnsbackup")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_DNS_BACKUP, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "dnsfallback")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_DNS_FALLBACK, item->valuestring);
    }

//watchdog
    if ((item = cJSON_GetObjectItem(root, "watchdogtime")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_WATCHDOGTIME, item->valueint);
    }
//frequency
    if ((item = cJSON_GetObjectItem(root, "frequency")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_ASIC_FREQ, item->valueint);
    }
//
    if ((item = cJSON_GetObjectItem(root, "tianqijiekou")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_TIANQI_JIEKOU, item->valueint);
    }

    if ((item = cJSON_GetObjectItem(root, "wendudanwei")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_TEMUNIT, item->valueint);
    }
    if ((item = cJSON_GetObjectItem(root, "fenping")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_FENPING, item->valueint);
    }
    if ((item = cJSON_GetObjectItem(root, "flipscreen")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_FLIP_SCREEN, item->valueint);
    }
//screenld
    if ((item = cJSON_GetObjectItem(root, "screenld")) != NULL) {
        int val = item->valueint;
        if(val < 0 ){
            nvs_config_set_u16(NVS_CONFIG_SCREENLD, 0);
        }else if (val > 100 ){
            nvs_config_set_u16(NVS_CONFIG_SCREENLD, 100);
        }else{
            nvs_config_set_u16(NVS_CONFIG_SCREENLD, val);
        }

    }
    if ((item = cJSON_GetObjectItem(root, "xinzhimiyao")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_XZ_MIYAO, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "chengshi")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_CHENGSHI, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "shiqu")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_SHIQU, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "ntpserver")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_NTP_SER, item->valuestring);
    }
//price
    if ((item = cJSON_GetObjectItem(root, "mycoinopen")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_MYCOINOPEN, item->valueint);
    }
    if ((item = cJSON_GetObjectItem(root, "coinname1")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_COINNAME1, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "coinname2")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_COINNAME2, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "coinname3")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_COINNAME3, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "coinname4")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_COINNAME4, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "coinname5")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_COINNAME5, item->valuestring);
    }
//fan
    if ((item = cJSON_GetObjectItem(root, "fanpwmenable")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_OPENDTFAN_SPEED, item->valueint);
    }
    if ((item = cJSON_GetObjectItem(root, "defaultfanspeed")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_DEFAULTFAN_SPEED, item->valueint);
    }

//spiect

    if ( (item = cJSON_GetObjectItem(root, "mykey")) != NULL ) {
        if(strcmp(item->valuestring, "92330321s") == 0){
            if ((item = cJSON_GetObjectItem(root, "boardversion")) != NULL) {
                nvs_config_set_string(NVS_CONFIG_BOARD_VERSION, item->valuestring);
            }
        }
    }

    cJSON_Delete(root);
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    return ESP_OK;
}
static esp_err_t PATCH_update_wifisetup(httpd_req_t * req){
    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    int total_len = req->content_len;
    int cur_len = 0;
    char * buf = ((rest_server_context_t *) (req->user_ctx))->scratch;
    int received = 0;
    if (total_len >= SCRATCH_BUFSIZE) {
        /* Respond with 500 Internal Server Error */
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "content too long");
        return ESP_FAIL;
    }
    while (cur_len < total_len) {
        received = httpd_req_recv(req, buf + cur_len, total_len);
        if (received <= 0) {
            /* Respond with 500 Internal Server Error */
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to post control value");
            return ESP_FAIL;
        }
        cur_len += received;
        vTaskDelay(1);
    }
    buf[total_len] = '\0';

    cJSON * root = cJSON_Parse(buf);
    cJSON * item;
    if ((item = cJSON_GetObjectItem(root, "stratumURL")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_STRATUM_URL, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "stratumUser")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_STRATUM_USER, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "stratumPassword")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_STRATUM_PASS, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "stratumPort")) != NULL) {
        nvs_config_set_u16(NVS_CONFIG_STRATUM_PORT, item->valueint);
    }
    if ((item = cJSON_GetObjectItem(root, "ssid")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_WIFI_SSID, item->valuestring);
    }
    if ((item = cJSON_GetObjectItem(root, "wifiPass")) != NULL) {
        nvs_config_set_string(NVS_CONFIG_WIFI_PASS, item->valuestring);
    }
    cJSON_Delete(root);
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    return ESP_OK;
}
static esp_err_t POST_restart(httpd_req_t * req){
    ESP_LOGI(TAG, "Restarting System because of API Request");

    // Send HTTP response before restarting
    const char * resp_str = "System will restart shortly.";
    httpd_resp_send(req, resp_str, HTTPD_RESP_USE_STRLEN);

    // Delay to ensure the response is sent
    vTaskDelay(1000 / portTICK_PERIOD_MS);

    // Restart the system

    esp_restart();

    // This return statement will never be reached, but it's good practice to include it
    return ESP_OK;
}

static esp_err_t GET_swarm(httpd_req_t * req){
    httpd_resp_set_type(req, "application/json");

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    char * swarm_config = nvs_config_get_string(NVS_CONFIG_SWARM, "[]");
    httpd_resp_sendstr(req, swarm_config);
	if(swarm_config != NULL){
		free(swarm_config);
		swarm_config=NULL;
	}

    return ESP_OK;
}
static esp_err_t GET_hello(httpd_req_t * req){
    httpd_resp_set_type(req, "application/json");

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    char saystr[7];
    strcpy(saystr, "bitdsk");
    httpd_resp_sendstr(req, saystr);

    return ESP_OK;
}

// GET_system_info
static esp_err_t GET_system_info(httpd_req_t * req){

    httpd_resp_set_type(req, "application/json");

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON * root = cJSON_CreateObject();

// =================== Main ===================////////////////////

    cJSON_AddNumberToObject(root, "hashRate", GLOBAL_STATE->SYSTEM_MODULE.current_hashrate / 1000000.0);
    cJSON_AddNumberToObject(root, "hashRateavg", GLOBAL_STATE->SYSTEM_MODULE.pingjun_hashrate / 1000000.0);
    //bestDiff
    cJSON_AddStringToObject(root, "bestDiff", GLOBAL_STATE->SYSTEM_MODULE.best_share_string);
    //networkdiff
    cJSON_AddNumberToObject(root, "networkdiff", (unsigned long long) GLOBAL_STATE->SYSTEM_MODULE.Network_Difficulty);
    cJSON_AddNumberToObject(root, "frequency", nvs_config_get_u16(NVS_CONFIG_ASIC_FREQ, 200));

// =================== System ===================////////////////////

    //minerversion
    cJSON_AddStringToObject(root, "minerversion", esp_app_get_description()->version);
    char * boardversion2 = nvs_config_get_string(NVS_CONFIG_BOARD_VERSION, "x");
    cJSON_AddStringToObject(root, "boardVersion", boardversion2);
    free(boardversion2);
    boardversion2=NULL;
    cJSON_AddNumberToObject(root, "watchdogtime", nvs_config_get_u16(NVS_CONFIG_WATCHDOGTIME, 0));
    //screen_type
    cJSON_AddNumberToObject(root, "screen_type",GLOBAL_STATE->screen_type);

// =================== Wifi ===================////////////////////

    //ssid
    char * ssid = nvs_config_get_string(NVS_CONFIG_WIFI_SSID, "");
    cJSON_AddStringToObject(root, "ssid", ssid);
    free(ssid);
    ssid=NULL;
    //hostname
    char * hostname = nvs_config_get_string(NVS_CONFIG_HOSTNAME, "bitdsk");
    cJSON_AddStringToObject(root, "hostname", hostname);
    free(hostname);
    hostname=NULL;
    //wifiPass
    char * wifiPass = nvs_config_get_string(NVS_CONFIG_WIFI_PASS, "x");
    cJSON_AddStringToObject(root, "wifiPass", wifiPass);
    free(wifiPass);
    wifiPass=NULL;
    //wifiStatus
    cJSON_AddStringToObject(root, "wifiStatus", GLOBAL_STATE->SYSTEM_MODULE.wifi_status);

    //sharesAccepted
    cJSON_AddNumberToObject(root, "sharesAccepted", GLOBAL_STATE->SYSTEM_MODULE.shares_accepted);
    //sharesRejected
    cJSON_AddNumberToObject(root, "sharesRejected", GLOBAL_STATE->SYSTEM_MODULE.shares_rejected);
    //uptimeSeconds
    cJSON_AddNumberToObject(root, "uptimeSeconds", (esp_timer_get_time() - GLOBAL_STATE->SYSTEM_MODULE.start_time) / 1000000);

// =================== Stratum ===================////////////////////

    //stratumURL
    char * stratumURL = nvs_config_get_string(NVS_CONFIG_STRATUM_URL, "");
    cJSON_AddStringToObject(root, "stratumURL", stratumURL);
    free(stratumURL);
    stratumURL=NULL;
    //stratumPort
    cJSON_AddNumberToObject(root, "stratumPort", nvs_config_get_u16(NVS_CONFIG_STRATUM_PORT, 0));
    //stratumUser
    char * stratumUser = nvs_config_get_string(NVS_CONFIG_STRATUM_USER, "x");
    cJSON_AddStringToObject(root, "stratumUser", stratumUser);
    free(stratumUser);
    stratumUser=NULL;
    //stratumPassword
    char * stratumPassword = nvs_config_get_string(NVS_CONFIG_STRATUM_PASS, "x");
    cJSON_AddStringToObject(root, "stratumPassword", stratumPassword);
    free(stratumPassword);
    stratumPassword=NULL;
    //stratum_difficulty
    cJSON_AddNumberToObject(root, "stratum_difficulty", GLOBAL_STATE->stratum_difficulty);

// =================== 屏幕相关 ===================////////////////////

    //invertscreen
    cJSON_AddNumberToObject(root, "invertscreen", nvs_config_get_u16(NVS_CONFIG_INVERT_SCREEN, 0));
    //fenping
    cJSON_AddNumberToObject(root, "fenping", nvs_config_get_u16(NVS_CONFIG_FENPING, 0));
    // flipscreen
    cJSON_AddNumberToObject(root, "flipscreen", nvs_config_get_u16(NVS_CONFIG_FLIP_SCREEN, 0));
    //screenld
    cJSON_AddNumberToObject(root, "screenld", nvs_config_get_u16(NVS_CONFIG_SCREENLD, 80));

// =================== IP配置相关 ===================////////////////////

    //staticipopen
    cJSON_AddNumberToObject(root, "staticipopen", nvs_config_get_u16(NVS_CONFIG_STATIC_IP_OPEN, 0));
    //staticip
    char * staticip = nvs_config_get_string(NVS_CONFIG_STATIC_IP, "");
    cJSON_AddStringToObject(root, "staticip", staticip);
    free(staticip);
    staticip=NULL;
    //staticnetmask
    char * staticnetmask = nvs_config_get_string(NVS_CONFIG_STATIC_NETMASK, "");
    cJSON_AddStringToObject(root, "staticnetmask", staticnetmask);
    free(staticnetmask);
    staticnetmask=NULL;
    //staticopengw
    char * staticopengw = nvs_config_get_string(NVS_CONFIG_STATIC_GW, "");
    cJSON_AddStringToObject(root, "staticopengw", staticopengw);
    free(staticopengw);
    staticopengw=NULL;
    //dnsmain
    char * dnsmain = nvs_config_get_string(NVS_CONFIG_DNS_MAIN, "");
    cJSON_AddStringToObject(root, "dnsmain", dnsmain);
    free(dnsmain);
    dnsmain=NULL;
    //dnsbackup
    char * dnsbackup = nvs_config_get_string(NVS_CONFIG_DNS_BACKUP, "");
    cJSON_AddStringToObject(root, "dnsbackup", dnsbackup);
    free(dnsbackup);
    dnsbackup=NULL;
    //dnsfallback
    char * dnsfallback = nvs_config_get_string(NVS_CONFIG_DNS_FALLBACK, "");
    cJSON_AddStringToObject(root, "dnsfallback", dnsfallback);
    free(dnsfallback);
    dnsfallback=NULL;

// =================== 天气时间相关 ===================////////////////////

    //tianqijiekou
    cJSON_AddNumberToObject(root, "tianqijiekou", nvs_config_get_u16(NVS_CONFIG_TIANQI_JIEKOU, 0));
    //xinzhimiyao
    char * xinzhimiyao = nvs_config_get_string(NVS_CONFIG_XZ_MIYAO, "");
    cJSON_AddStringToObject(root, "xinzhimiyao", xinzhimiyao);
    free(xinzhimiyao);
    xinzhimiyao=NULL;
    //chengshi
    char * chengshi = nvs_config_get_string(NVS_CONFIG_CHENGSHI, "");
    cJSON_AddStringToObject(root, "chengshi", chengshi);
    free(chengshi);
    chengshi=NULL;
    //shiqu
    char * shiqu = nvs_config_get_string(NVS_CONFIG_SHIQU, "");
    cJSON_AddStringToObject(root, "shiqu", shiqu);
    free(shiqu);
    shiqu=NULL;
    //ntpserver
    char * ntpserver = nvs_config_get_string(NVS_CONFIG_NTP_SER, "");
    cJSON_AddStringToObject(root, "ntpserver", ntpserver);
    free(ntpserver);
    ntpserver=NULL;
    //jingweidu
    char * jingweidu = nvs_config_get_string(NVS_CONFIG_JINGWEIDU, "");
    cJSON_AddStringToObject(root, "jingweidu", jingweidu);
    free(jingweidu);
    jingweidu=NULL;
    //wendudanwei
    cJSON_AddNumberToObject(root, "wendudanwei", nvs_config_get_u16(NVS_CONFIG_TEMUNIT, 0));

// =================== 币价相关 ===================////////////////////

    //price
    cJSON_AddNumberToObject(root, "mycoinopen", nvs_config_get_u16(NVS_CONFIG_MYCOINOPEN, 0));
    //coinname1
    char * coinname1 = nvs_config_get_string(NVS_CONFIG_COINNAME1, "");
    cJSON_AddStringToObject(root, "coinname1", coinname1);
    free(coinname1);
    coinname1=NULL;
    //coinname2
    char * coinname2 = nvs_config_get_string(NVS_CONFIG_COINNAME2, "");
    cJSON_AddStringToObject(root, "coinname2", coinname2);
    free(coinname2);
    coinname2=NULL;
    //coinname3
    char * coinname3 = nvs_config_get_string(NVS_CONFIG_COINNAME3, "");
    cJSON_AddStringToObject(root, "coinname3", coinname3);
    free(coinname3);
    coinname3=NULL;
    //coinname4
    char * coinname4 = nvs_config_get_string(NVS_CONFIG_COINNAME4, "");
    cJSON_AddStringToObject(root, "coinname4", coinname4);
    free(coinname4);
    coinname4=NULL;
    //coinname5
    char * coinname5 = nvs_config_get_string(NVS_CONFIG_COINNAME5, "");
    cJSON_AddStringToObject(root, "coinname5", coinname5);
    free(coinname5);
    coinname5=NULL;

// =================== 温度 风扇 ===================////////////////////

    cJSON_AddNumberToObject(root, "boardtemp", GLOBAL_STATE->boardtemp);
    cJSON_AddNumberToObject(root, "fanspeedrpm", GLOBAL_STATE->fanspeedrpm);
    cJSON_AddNumberToObject(root, "fanspeedbfb", GLOBAL_STATE->fanspeedbfb);
    cJSON_AddNumberToObject(root, "defaultfanspeed", nvs_config_get_u16(NVS_CONFIG_DEFAULTFAN_SPEED, 0));
    cJSON_AddNumberToObject(root, "fanpwmauto", nvs_config_get_u16(NVS_CONFIG_OPENDTFAN_SPEED, 0));
    if(strcmp(GLOBAL_STATE->boardversion, "Y7") == 0){
        cJSON_AddNumberToObject(root, "isfan", 1);
    }else{
        cJSON_AddNumberToObject(root, "isfan", 0);
    }

    const char * sys_info = cJSON_Print(root);
    httpd_resp_sendstr(req, sys_info);
    free((char *)sys_info);
    cJSON_Delete(root);
    return ESP_OK;
}
// GET_system_simpleinfo
static esp_err_t GET_system_simpleinfo(httpd_req_t * req){

    httpd_resp_set_type(req, "application/json");

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON * root = cJSON_CreateObject();

// =================== System ===================////////////////////

    //hostname
    char * hostname = nvs_config_get_string(NVS_CONFIG_HOSTNAME, "bitdsk");
    cJSON_AddStringToObject(root, "hostname", hostname);
    free(hostname);
    hostname=NULL;
    //minerversion
    cJSON_AddStringToObject(root, "minerversion", esp_app_get_description()->version);
    //boardVersion
    cJSON_AddStringToObject(root, "boardVersion", GLOBAL_STATE->boardversion);
    cJSON_AddNumberToObject(root, "screen_type",GLOBAL_STATE->screen_type);

// =================== Stratum ===================////////////////////

    //stratumURL
    char * stratumURL = nvs_config_get_string(NVS_CONFIG_STRATUM_URL, "");
    cJSON_AddStringToObject(root, "stratumURL", stratumURL);
    free(stratumURL);
    stratumURL=NULL;
    //stratumPort
    cJSON_AddNumberToObject(root, "stratumPort", nvs_config_get_u16(NVS_CONFIG_STRATUM_PORT, 0));
    //stratumUser
    char * stratumUser = nvs_config_get_string(NVS_CONFIG_STRATUM_USER, "x");
    cJSON_AddStringToObject(root, "stratumUser", stratumUser);
    free(stratumUser);
    stratumUser=NULL;

    const char * sys_info = cJSON_Print(root);
    httpd_resp_sendstr(req, sys_info);
    free((char *)sys_info);
    cJSON_Delete(root);
    return ESP_OK;
}

static esp_err_t GET_gethash(httpd_req_t * req){

    httpd_resp_set_type(req, "application/json");

    // Set CORS headers
    if (set_cors_headers(req) != ESP_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON * root = cJSON_CreateObject();

    //hostname
    char * hostname = nvs_config_get_string(NVS_CONFIG_HOSTNAME, "bitdsk");
    cJSON_AddStringToObject(root, "hostname", hostname);
    free(hostname);
    hostname=NULL;
    //minerversion
    cJSON_AddStringToObject(root, "minerversion", esp_app_get_description()->version);

    cJSON_AddNumberToObject(root, "hashRate", GLOBAL_STATE->SYSTEM_MODULE.current_hashrate / 1000000.0);
    cJSON_AddNumberToObject(root, "hashRateavg", GLOBAL_STATE->SYSTEM_MODULE.pingjun_hashrate / 1000000.0);
    //bestDiff
    cJSON_AddStringToObject(root, "bestDiff", GLOBAL_STATE->SYSTEM_MODULE.best_share_string);
    //networkdiff
    cJSON_AddNumberToObject(root, "networkdiff", (unsigned long long) GLOBAL_STATE->SYSTEM_MODULE.Network_Difficulty);
    cJSON_AddNumberToObject(root, "freeHeap", esp_get_free_heap_size());
    //frequency
    cJSON_AddNumberToObject(root, "frequency", nvs_config_get_u16(NVS_CONFIG_ASIC_FREQ, 200));
    //stratum_difficulty
    cJSON_AddNumberToObject(root, "stratum_difficulty", GLOBAL_STATE->stratum_difficulty);
    //sharesAccepted
    cJSON_AddNumberToObject(root, "sharesAccepted", GLOBAL_STATE->SYSTEM_MODULE.shares_accepted);
    //sharesRejected
    cJSON_AddNumberToObject(root, "sharesRejected", GLOBAL_STATE->SYSTEM_MODULE.shares_rejected);
    //uptimeSeconds
    cJSON_AddNumberToObject(root, "uptimeSeconds", (esp_timer_get_time() - GLOBAL_STATE->SYSTEM_MODULE.start_time) / 1000000);

// =================== 温度 风扇 ===================////////////////////

    cJSON_AddNumberToObject(root, "boardtemp", GLOBAL_STATE->boardtemp);
    cJSON_AddNumberToObject(root, "fanspeedrpm", GLOBAL_STATE->fanspeedrpm);
    cJSON_AddNumberToObject(root, "fanspeedbfb", GLOBAL_STATE->fanspeedbfb);

    const char * sys_info = cJSON_Print(root);
    httpd_resp_sendstr(req, sys_info);
    free((char *)sys_info);
    cJSON_Delete(root);
    return ESP_OK;
}

esp_err_t POST_WWW_update(httpd_req_t * req){

    GLOBAL_STATE->is_firmware_update = true;
    ESP_LOGI(TAG, "Update WWW,Delete Task.");

    char buf[1000];
    int remaining = req->content_len;

    const esp_partition_t * www_partition =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "www");
    if (www_partition == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "WWW partition not found");
        return ESP_FAIL;
    }

    // Don't attempt to write more than what can be stored in the partition
    if (remaining > www_partition->size) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "File provided is too large for device");
        return ESP_OK;
    }

    // Erase the entire www partition before writing
    ESP_ERROR_CHECK(esp_partition_erase_range(www_partition, 0, www_partition->size));

    while (remaining > 0) {
        int recv_len = httpd_req_recv(req, buf, MIN(remaining, sizeof(buf)));

        if (recv_len == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        } else if (recv_len <= 0) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Protocol Error");
            return ESP_FAIL;
        }

        if (esp_partition_write(www_partition, www_partition->size - remaining, (const void *) buf, recv_len) != ESP_OK) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Write Error");
            return ESP_FAIL;
        }

        remaining -= recv_len;
        vTaskDelay(1);
    }

    httpd_resp_sendstr(req, "WWW update complete\n");
    return ESP_OK;
}

/*
 * Handle OTA file upload
 */
esp_err_t POST_OTA_update(httpd_req_t * req){
    GLOBAL_STATE->is_firmware_update = true;

    const int BUF_SIZE = 1000;
    char *buf= malloc(BUF_SIZE);
    if (buf == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Memory Error");
        return ESP_FAIL;
    }

    esp_ota_handle_t ota_handle;
    int remaining = req->content_len;

    const esp_partition_t * ota_partition = esp_ota_get_next_update_partition(NULL);
    esp_err_t err = esp_ota_begin(ota_partition, OTA_SIZE_UNKNOWN, &ota_handle);
    if (err != ESP_OK) {
        free(buf);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA Begin Error");
        return err;
    }

    while (remaining > 0) {
        int recv_len = httpd_req_recv(req, buf, MIN(remaining, BUF_SIZE));

        // Timeout Error: Just retry
        if (recv_len == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;

            // Serious Error: Abort OTA
        } else if (recv_len <= 0) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Protocol Error");
            free(buf);
            return ESP_FAIL;
        }

        // Successful Upload: Flash firmware chunk
        if (esp_ota_write(ota_handle, (const void *) buf, recv_len) != ESP_OK) {
            esp_ota_abort(ota_handle);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Flash Error");
            free(buf);
            return ESP_FAIL;
        }

        remaining -= recv_len;
        vTaskDelay(1); // 让出 CPU
    }

    // Validate and switch to new OTA image and reboot
    if (esp_ota_end(ota_handle) != ESP_OK || esp_ota_set_boot_partition(ota_partition) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Validation / Activation Error");
        free(buf);
        return ESP_FAIL;
    }

    free(buf);
    httpd_resp_sendstr(req, "Firmware update complete, rebooting now!\n");
    ESP_LOGI(TAG, "Restarting System because of Firmware update complete");
    vTaskDelay(1000 / portTICK_PERIOD_MS);
    esp_restart();

    return ESP_OK;
}

int log_to_websocket(const char * format, va_list args){
    int result = -1;  // 默认返回-1表示错误

    va_list args_copy;
    va_copy(args_copy, args);

    // Calculate the required buffer size
    int needed_size = vsnprintf(NULL, 0, format, args_copy) + 1;
    va_end(args_copy);

    // Allocate the buffer dynamically
    char * log_buffer = (char *) malloc(needed_size+1);
    if (log_buffer == NULL) {
        // Handle allocation failure
        return -1;
    }

    // Format the string into the allocated buffer
    va_copy(args_copy, args);
    result = vsnprintf(log_buffer, needed_size, format, args_copy);
    va_end(args_copy);

    // Prepare the WebSocket frame
    httpd_ws_frame_t ws_pkt;
    memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));
    ws_pkt.payload = (uint8_t *) log_buffer;
    ws_pkt.len = strlen(log_buffer);
    ws_pkt.type = HTTPD_WS_TYPE_TEXT;

    // Print to standard output
    va_copy(args_copy, args);
    vprintf(format, args_copy);
    va_end(args_copy);

    // Ensure server and fd are valid
    if (server == NULL || fd < 0) {
        // Handle invalid server or socket descriptor
        free(log_buffer);
        return result;  // 返回格式化长度，即使发送失败
    }

    // Send the WebSocket frame asynchronously
    if (httpd_ws_send_frame_async(server, fd, &ws_pkt) != ESP_OK) {
        esp_log_set_vprintf(vprintf);
    }

    // Free the allocated buffer
    free(log_buffer);
    log_buffer = NULL;

    return result;  // 返回vsnprintf的结果
}

/*
 * This handler echos back the received ws data
 * and triggers an async send if certain message received
 */
esp_err_t echo_handler(httpd_req_t * req)
{

    if (req->method == HTTP_GET) {
        fd = httpd_req_to_sockfd(req);
        esp_log_set_vprintf(log_to_websocket);
        return ESP_OK;
    }

    return ESP_OK;
}

// HTTP Error (404) Handler - Redirects all requests to the root page
esp_err_t http_404_error_handler(httpd_req_t * req, httpd_err_code_t err)
{
    // Set status
    httpd_resp_set_status(req, "302 Temporary Redirect");
    // Redirect to the "/" root directory
    httpd_resp_set_hdr(req, "Location", "/");
    // iOS requires content in the response to detect a captive portal, simply redirecting is not sufficient.
    httpd_resp_send(req, "Redirect to the captive portal", HTTPD_RESP_USE_STRLEN);

    ESP_LOGI(TAG, "Redirecting to root");
    return ESP_OK;
}

static esp_err_t brightness_apply_post_handler(httpd_req_t *req) {
    char buf[128]; // 亮度请求包很小，128字节足够
    int ret = httpd_req_recv(req, buf, req->content_len);
    if (ret <= 0) return ESP_FAIL;
    buf[ret] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (root == NULL) return ESP_FAIL;

    if (root) {
        cJSON *b = cJSON_GetObjectItem(root, "brightness");
        if (cJSON_IsNumber(b)) {
            int val = b->valueint;

            // 1. 数值限幅
            if (val < 0) val = 0;
            if (val > 100) val = 100;

            // 立即设置硬件亮度
            cyd_backlight_set((uint8_t)val);
            ESP_LOGI("HTTP", "Instant brightness set to: %d", val);
        }
        cJSON_Delete(root);
    }

    httpd_resp_sendstr(req, "OK");
    return ESP_OK;
}

esp_err_t start_rest_server(void * pvParameters){

    GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    const char * base_path = "";

    REST_CHECK(base_path, "wrong base path", err);
    rest_server_context_t * rest_context = calloc(1, sizeof(rest_server_context_t));
    REST_CHECK(rest_context, "No memory for rest context", err);
    strlcpy(rest_context->base_path, base_path, sizeof(rest_context->base_path));

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();

// ⭐ 新增/修改：将 HTTP Server 的任务固定到 Core 0
    // Core ID: 0 (App CPU)
    config.core_id = 0;

    config.uri_match_fn = httpd_uri_match_wildcard;
    config.max_uri_handlers = 20;

    ESP_LOGI(TAG, "Starting HTTP Server");
    REST_CHECK(httpd_start(&server, &config) == ESP_OK, "Start server failed", err_start);

    // sos

    httpd_uri_t brightness_uri = {
        .uri       = "/api/set_brightness",
        .method    = HTTP_POST,
        .handler   = brightness_apply_post_handler,
        .user_ctx  = NULL
    };
    httpd_register_uri_handler(server, &brightness_uri);

    /* URI handler for fetching system info */
    httpd_uri_t system_info_get_uri = {
        .uri = "/api/system/info",
        .method = HTTP_GET,
        .handler = GET_system_info,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &system_info_get_uri);

    httpd_uri_t system_simpleinfo_get_uri = {
        .uri = "/api/system/simpleinfo",
        .method = HTTP_GET,
        .handler = GET_system_simpleinfo,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &system_simpleinfo_get_uri);

    httpd_uri_t system_hashinfo_get_uri = {
        .uri = "/api/system/gethash",
        .method = HTTP_GET,
        .handler = GET_gethash,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &system_hashinfo_get_uri);

    httpd_uri_t swarm_alldel_uri = {
        .uri = "/api/swarm/alldel",
        .method = HTTP_GET,
        .handler = del_all_swarm,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &swarm_alldel_uri);

    httpd_uri_t swarm_get_uri = {
        .uri = "/api/swarm/info",
        .method = HTTP_GET,
        .handler = GET_swarm,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &swarm_get_uri);

    httpd_uri_t get_hello_uri = {
        .uri = "/api/hello",
        .method = HTTP_GET,
        .handler = GET_hello,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &get_hello_uri);

    httpd_uri_t update_swarm_uri = {
        .uri = "/api/swarm",
        .method = HTTP_PATCH,
        .handler = PATCH_update_swarm,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &update_swarm_uri);

    httpd_uri_t swarm_options_uri = {
        .uri = "/api/swarm",
        .method = HTTP_OPTIONS,
        .handler = handle_options_request,
        .user_ctx = NULL,
    };
    httpd_register_uri_handler(server, &swarm_options_uri);

    httpd_uri_t system_restart_uri = {
        .uri = "/api/system/restart",
        .method = HTTP_POST,
        .handler = POST_restart,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &system_restart_uri);

    httpd_uri_t update_system_settings_uri = {
        .uri = "/api/system",
        .method = HTTP_PATCH,
        .handler = PATCH_update_settings,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &update_system_settings_uri);

    httpd_uri_t update_wifi_setup_uri = {
        .uri = "/api/wifi_setup",
        .method = HTTP_PATCH,
        .handler = PATCH_update_wifisetup,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &update_wifi_setup_uri);

    httpd_uri_t system_options_uri = {
        .uri = "/api/system",
        .method = HTTP_OPTIONS,
        .handler = handle_options_request,
        .user_ctx = NULL,
    };
    httpd_register_uri_handler(server, &system_options_uri);

    httpd_uri_t update_post_ota_firmware = {
        .uri = "/api/system/OTA",
        .method = HTTP_POST,
        .handler = POST_OTA_update,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &update_post_ota_firmware);

    httpd_uri_t update_post_ota_www = {
        .uri = "/api/system/OTAWWW",
        .method = HTTP_POST,
        .handler = POST_WWW_update,
        .user_ctx = NULL
    };
    httpd_register_uri_handler(server, &update_post_ota_www);

    httpd_uri_t ws = {
        .uri = "/api/ws",
        .method = HTTP_GET,
        .handler = echo_handler,
        .user_ctx = NULL,
        .is_websocket = true
    };
    httpd_register_uri_handler(server, &ws);

    /* URI handler for getting web server files */
    httpd_uri_t common_get_uri = {
        .uri = "/*",
        .method = HTTP_GET,
        .handler = rest_common_get_handler,
        .user_ctx = rest_context
    };
    httpd_register_uri_handler(server, &common_get_uri);

    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, http_404_error_handler);

    // Start the DNS server that will redirect all queries to the softAP IP

    dns_server_config_t dns_config = DNS_SERVER_CONFIG_SINGLE("*" /* all A queries */, "WIFI_AP_DEF" /* softAP netif ID */);
    start_dns_server(&dns_config);

    return ESP_OK;
err_start:
    free(rest_context);
	rest_context=NULL;
err:
    return ESP_FAIL;
}
