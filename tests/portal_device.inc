// Opt-in board check. Drive the real HTTP handlers via lwIP on the AP address.
// No physical phone or real router credentials are involved.
static EXT_RAM_BSS_ATTR qg_net_state_t probe;
static bool wait_for_setup(qg_setup_phase_t phase,int seconds)
{
    for(int i=0;i<seconds*10;i++){
        qg_net_snapshot(&probe);
        if(probe.portal && !probe.scanning && probe.phase==phase) return true;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return false;
}
static int request_code(const char *path,const char *post)
{
    esp_http_client_config_t config={
        .host="192.168.4.1",.port=80,.path=path,.timeout_ms=4500,.disable_auto_redirect=true,
        .transport_type=HTTP_TRANSPORT_OVER_TCP,.method=post?HTTP_METHOD_POST:HTTP_METHOD_GET
    };
    esp_http_client_handle_t client=esp_http_client_init(&config);
    if(!client) return -1;
    if(post){
        esp_http_client_set_header(client,"X-QG","1");
        esp_http_client_set_header(client,"Content-Type","application/json");
        esp_http_client_set_post_field(client,post,strlen(post));
    }
    esp_err_t rc=esp_http_client_perform(client);
    int status=esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    ESP_LOGI(TAG,"portal test %s %s HTTP=%d rc=%s",post?"POST":"GET",path,status,esp_err_to_name(rc));
    return rc==ESP_OK?status:-1;
}
static void portal_test(void *param)
{
    (void)param;
    vTaskDelay(pdMS_TO_TICKS(2500));
    options_t before={0},after={0};
    bool had=load("config1",&before,sizeof before);
    char trial[145],original[17]={0};
    snprintf(trial,sizeof trial,"{\"action\":\"wifi\",\"ssid\":\"QG-NOT-REAL-%08x%08x\",\"key\":\"%08x%08x\"}",
             (unsigned)esp_random(),(unsigned)esp_random(),(unsigned)esp_random(),(unsigned)esp_random());
    qg_portal(true);
    vTaskDelay(pdMS_TO_TICKS(1500));
    bool ok=wait_for_setup(QG_SETUP_READY,22);
    SET_TEXT(original,probe.ap_key);
    if(ok) ok=request_code("/generate_204",NULL)==303 && request_code("/",NULL)==200 &&
              request_code("/api",NULL)==200 && request_code("/status",NULL)==200;
    for(int i=0;ok && i<2;i++){
        ok=request_code("/api",trial)==200 && wait_for_setup(QG_SETUP_FAILED,33) &&
           !strcmp(original,probe.ap_key) && !probe.connected && probe.error[0] &&
           request_code("/status",NULL)==200;
        ESP_LOGI(TAG,"portal test attempt=%d retained=%d",i+1,ok);
    }
    ok=ok && load("config1",&after,sizeof after)==had && !memcmp(&before,&after,sizeof before);
    qg_portal(false);
    vTaskDelay(pdMS_TO_TICKS(1500));
    qg_net_snapshot(&probe);
    ESP_LOGI(TAG,"portal test result=%d",ok && !probe.portal && !probe.ap_key[0]);
    vTaskDelete(NULL);
}
