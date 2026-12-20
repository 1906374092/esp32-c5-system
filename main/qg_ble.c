// BLE central. Only user-confirmed peers may connect. Keys stay in NimBLE's NVS store.
#include "qg_ble.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "host/ble_sm.h"
#include "host/util/util.h"
#include "nvs.h"

void ble_store_config_init(void);
static qg_ble_state_t st;
static SemaphoreHandle_t lock;
static QueueHandle_t msgs;
static ble_addr_t addresses[QG_PEERS];
static uint8_t own_type;
static uint16_t conn=BLE_HS_CONN_HANDLE_NONE;
static int selected=-1;
static bool synced,closing,secure,save_failed;
// Each GAP callback carries the originating attempt. A canceled connection may
// still succeed asynchronously, even after a different row has been selected.
static uintptr_t attempt;
static uint32_t challenge,shown_challenge;
typedef struct { qg_ble_cmd_t cmd; int index; uint32_t challenge; } command_t;
#define TAKE() xSemaphoreTake(lock,portMAX_DELAY)
#define GIVE() xSemaphoreGive(lock)
static void status(const char *s){snprintf(st.status,sizeof st.status,"%s",s);++st.revision;}
bool qg_ble_snapshot(qg_ble_state_t *out){
    if(!lock||!xSemaphoreTake(lock,0)) return false;
    bool changed=st.revision!=out->revision;
    if(changed){*out=st;shown_challenge=st.confirm?challenge:0;}
    GIVE();return changed;
}
bool qg_ble_request(qg_ble_cmd_t c,int i){
    command_t v={.cmd=c,.index=i};
    if(c==BT_ACCEPT || c==BT_REJECT){
        if(!lock) return false;
        TAKE();v.challenge=shown_challenge;GIVE();
        if(!v.challenge) return false;
    }
    return msgs && xQueueSend(msgs,&v,0)==pdTRUE;
}
static void save_enabled(bool on) {
    nvs_handle_t n;
    esp_err_t rc=nvs_open("qg_ble",NVS_READWRITE,&n);
    if(rc==ESP_OK){
        rc=nvs_set_u8(n,"enabled",on);
        if(rc==ESP_OK) rc=nvs_commit(n);
        nvs_close(n);
    }
    TAKE();save_failed=rc!=ESP_OK;
    if(save_failed) status("蓝牙开关未保存");
    GIVE();
}
static void set_address(int i,const ble_addr_t *a){
    addresses[i]=*a;
    const uint8_t *p=a->val;
    snprintf(st.peers[i].addr,sizeof st.peers[i].addr,"%02X:%02X:%02X:%02X:%02X:%02X",
             p[5],p[4],p[3],p[2],p[1],p[0]);
}
static int peer(const ble_addr_t *a){
    for(int i=0;i<st.count;i++) if(!ble_addr_cmp(a,&addresses[i])) return i;
    if(st.count>=QG_PEERS) return -1;
    int i=st.count++;
    st.peers[i]=(qg_peer_t){0};
    set_address(i,a);
    ++st.revision;
    return i;
}
// Returns the current number of records, or -1 when the key store is unavailable.
static int bond_records(const ble_addr_t *wanted,bool *found,bool refresh){
    ble_addr_t a[CONFIG_BT_NIMBLE_MAX_BONDS];
    int n=0;
    if(found) *found=false;
    if(ble_store_util_bonded_peers(a,&n,CONFIG_BT_NIMBLE_MAX_BONDS)) return -1;
    if(wanted && found) for(int j=0;j<n;j++) if(!ble_addr_cmp(wanted,&a[j])) *found=true;
    if(!refresh) return n;
    TAKE();
    st.count=0;selected=-1;
    for(int j=0;j<n;j++){
        int i=peer(&a[j]);
        if(i>=0) st.peers[i].bonded=true;
    }
    ++st.revision;
    GIVE();
    return n;
}
static void sync_cb(void){
    int rc=ble_hs_util_ensure_addr(0);
    if(!rc) rc=ble_hs_id_infer_auto(0,&own_type);
    bool read_ok=!rc && bond_records(NULL,NULL,true)>=0;
    TAKE();synced=!rc;
    status(rc?"蓝牙启动失败":!read_ok?"绑定信息读取失败":save_failed?"蓝牙开关未保存":
           st.enabled?"蓝牙已开启":"蓝牙已关闭");GIVE();
    ESP_LOGI("qg_ble","host sync=%d",!rc);
}
static void reset_cb(int reason){
    TAKE();synced=false;st.scanning=st.connecting=st.confirm=false;
    if(selected>=0) st.peers[selected].linked=false;
    ++attempt;selected=-1;secure=closing=false;
    conn=BLE_HS_CONN_HANDLE_NONE;status("蓝牙重新启动中");GIVE();
}
static void host(void *p){nimble_port_run();nimble_port_freertos_deinit();}
static bool current(uint16_t handle,void *arg){
    return st.enabled && !closing && handle==conn && selected>=0 && (uintptr_t)arg==attempt;
}
static bool can_use_gatt(uint16_t handle,void *arg){
    TAKE();bool ok=current(handle,arg) && secure;GIVE();
    return ok;
}
// Suppress both new GATT operations and late notifications before asking the
// controller to close. Never hold the state lock across a NimBLE callback.
static void close_link(uint16_t handle,void *arg,const char *reason){
    TAKE();
    bool stop=conn==handle && handle!=BLE_HS_CONN_HANDLE_NONE && (uintptr_t)arg==attempt && !closing;
    if(stop){
        closing=true;secure=st.confirm=false;
        status(reason);
    }
    GIVE();
    if(!stop) return;
    int rc=ble_gap_terminate(handle,BLE_ERR_REM_USER_CONN_TERM);
    if(rc && rc!=BLE_HS_EALREADY){
        TAKE();
        if(conn==handle && (uintptr_t)arg==attempt){
            closing=false;
            if(rc==BLE_HS_ENOTCONN){
                if(selected>=0) st.peers[selected].linked=false;
                selected=-1;conn=BLE_HS_CONN_HANDLE_NONE;++st.revision;
            }else status("断开失败，请重试");
        }
        GIVE();
    }
}
// Supported button profiles use a notify characteristic (TI FFE1 or Nordic LBS).
static uint16_t button_handle,button_end;
static int dsc_cb(uint16_t c,const struct ble_gatt_error *err,uint16_t h,
                  const struct ble_gatt_dsc *d,void *arg){
    if(!can_use_gatt(c,arg)) return BLE_HS_EDONE;
    if(!err->status && ble_uuid_u16(&d->uuid.u)==0x2902){
        uint8_t value[]={1,0};
        ble_gattc_write_flat(c,d->handle,value,sizeof value,NULL,NULL);
        return BLE_HS_EDONE;
    }
    return 0;
}
static int chr_cb(uint16_t c,const struct ble_gatt_error *err,const struct ble_gatt_chr *ch,void *arg){
    if(!can_use_gatt(c,arg)) return BLE_HS_EDONE;
    if(err->status==BLE_HS_EDONE && button_handle && button_end>button_handle)
        ble_gattc_disc_all_dscs(c,button_handle,button_end,dsc_cb,arg);
    else if(!err->status){
        static const ble_uuid128_t lbs=BLE_UUID128_INIT(0x23,0xd1,0xbc,0xea,0x5f,0x78,0x23,0x15,0xde,0xef,0x12,0x12,0x24,0x15,0,0);
        if(button_handle && button_end==0xffff) button_end=ch->def_handle-1;
        if(!button_handle && (ch->properties & BLE_GATT_CHR_PROP_NOTIFY) &&
           (ble_uuid_u16(&ch->uuid.u)==0xffe1 || !ble_uuid_cmp(&ch->uuid.u,&lbs.u)))
            button_handle=ch->val_handle;
    }
    return 0;
}
static void discover(uint16_t c,void *arg){
    if(!can_use_gatt(c,arg)) return;
    button_handle=0;button_end=0xffff;
    ble_gattc_disc_all_chrs(c,1,0xffff,chr_cb,arg);
}
static int gap(struct ble_gap_event *e,void *arg){
    switch(e->type){
    case BLE_GAP_EVENT_DISC:{
        struct ble_hs_adv_fields fields={0};
        if(ble_hs_adv_parse_fields(&fields,e->disc.data,e->disc.length_data)) break;
        if(e->disc.event_type!=BLE_HCI_ADV_RPT_EVTYPE_ADV_IND &&
           e->disc.event_type!=BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP &&
           e->disc.event_type!=BLE_HCI_ADV_RPT_EVTYPE_DIR_IND) break;
        TAKE();
        int i=st.scanning?peer(&e->disc.addr):-1;
        if(i>=0){
            qg_peer_t *v=&st.peers[i]; v->rssi=e->disc.rssi;
            if(fields.name && fields.name_len && !v->name[0]){
                snprintf(v->name,sizeof v->name,"%.*s",fields.name_len,(const char*)fields.name);
                ++st.revision;
            }
        }
        GIVE(); break;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:
        TAKE();st.scanning=false;status(st.enabled?"扫描结束":"蓝牙已关闭");
        ESP_LOGI("qg_ble","scan complete, listed=%d",st.count);GIVE();break;
    case BLE_GAP_EVENT_CONNECT:{
        TAKE();
        bool expected=(uintptr_t)arg==attempt && st.enabled && st.connecting && selected>=0;
        bool accept=expected && !e->connect.status;
        if(expected) st.connecting=false;
        if(accept){
            conn=e->connect.conn_handle;
            st.peers[selected].linked=true;
            st.notifications=0;
            closing=secure=st.confirm=false;
            status("已连接 · 正在配对");
        }else if(expected){selected=-1;status("连接失败，请重试");}
        GIVE();
        if(accept){
            int rc=ble_gap_security_initiate(e->connect.conn_handle);
            if(rc && rc!=BLE_HS_EALREADY)
                close_link(e->connect.conn_handle,arg,rc==BLE_HS_ESTORE_CAP?"绑定已满，请先忘记旧设备":"配对失败，请重试");
        }else if(!e->connect.status) ble_gap_terminate(e->connect.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
        break;
    }
    case BLE_GAP_EVENT_DISCONNECT:
        TAKE();
        if((uintptr_t)arg==attempt && conn==e->disconnect.conn.conn_handle){
            if(selected>=0) st.peers[selected].linked=false;
            st.connecting=st.confirm=secure=false;
            conn=BLE_HS_CONN_HANDLE_NONE;selected=-1;
            if(!closing) status(st.enabled?"已断开":"蓝牙已关闭");
            else ++st.revision; // Keep cancellation, capacity or persistence diagnostics.
            closing=false;
        }
        GIVE();break;
    case BLE_GAP_EVENT_ENC_CHANGE:{
        uint16_t handle=e->enc_change.conn_handle;
        struct ble_gap_conn_desc d;
        if(e->enc_change.status || ble_gap_conn_find(handle,&d) || !d.sec_state.encrypted){
            close_link(handle,arg,"配对失败，连接已取消");break;
        }
        bool stored=false;
        if(d.sec_state.bonded) bond_records(&d.peer_id_addr,&stored,false);
        TAKE();
        bool active=current(handle,arg) && !st.confirm;
        if(active){
            secure=true;
            if(stored){
                st.peers[selected].bonded=true;
                set_address(selected,&d.peer_id_addr);
                status("已连接 · 已绑定");
            }else status(d.sec_state.bonded?"已加密 · 绑定未保存":"已加密连接");
        }
        GIVE();
        if(active) discover(handle,arg);
        else close_link(handle,arg,"配对未确认");
        break;
    }
    case BLE_GAP_EVENT_PASSKEY_ACTION:{
        uint16_t handle=e->passkey.conn_handle;
        struct ble_sm_io io={.action=e->passkey.params.action};
        TAKE();
        if(!current(handle,arg)){GIVE();break;}
        if(io.action==BLE_SM_IOACT_NUMCMP){
            if(!++challenge) ++challenge;
            st.confirm=true;
            snprintf(st.status,sizeof st.status,"确认配对码 %06lu",(unsigned long)e->passkey.params.numcmp);
            ++st.revision;
        }else if(io.action==BLE_SM_IOACT_DISP){
            io.passkey=esp_random()%1000000;
            snprintf(st.status,sizeof st.status,"外设输入 %06lu",(unsigned long)io.passkey);
            ++st.revision;
        }
        GIVE();
        if(io.action==BLE_SM_IOACT_DISP){
            if(ble_sm_inject_io(handle,&io)) close_link(handle,arg,"配对码提交失败");
        }else if(io.action!=BLE_SM_IOACT_NONE && io.action!=BLE_SM_IOACT_NUMCMP)
            close_link(handle,arg,"不支持此配对方式");
        break;
    }
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        close_link(e->repeat_pairing.conn_handle,arg,"请先忘记设备再配对");
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    case BLE_GAP_EVENT_NOTIFY_RX:
        TAKE();
        if(current(e->notify_rx.conn_handle,arg) && secure && button_handle &&
           e->notify_rx.attr_handle==button_handle){
            ++st.notifications;status("收到外设通知");
        }
        GIVE();break;
    default:break;
    }
    return 0;
}

static void run(void *unused){
    bool initialized=false;
    command_t v;
    while(xQueueReceive(msgs,&v,portMAX_DELAY)){
        if(v.cmd==BT_ON){
            TAKE();st.enabled=true;status(synced?"蓝牙已开启":"启动中");GIVE();
            if(!initialized){
                if(nimble_port_init()!=ESP_OK){
                    TAKE();st.enabled=false;status("蓝牙初始化失败");GIVE();continue;
                }
                initialized=true;
                ble_hs_cfg.reset_cb=reset_cb;
                ble_hs_cfg.sync_cb=sync_cb;
                ble_hs_cfg.sm_io_cap=BLE_HS_IO_DISPLAY_YESNO;
                ble_hs_cfg.sm_bonding=1;
                ble_hs_cfg.sm_sc=1;
                ble_hs_cfg.sm_our_key_dist=BLE_SM_PAIR_KEY_DIST_ENC|BLE_SM_PAIR_KEY_DIST_ID;
                ble_hs_cfg.sm_their_key_dist=ble_hs_cfg.sm_our_key_dist;
                ble_store_config_init();
                nimble_port_freertos_init(host);
            }
            save_enabled(true);continue;
        }
        TAKE();
        uint16_t handle=conn;
        void *ticket=(void*)attempt;
        bool ok=synced && st.enabled, scanning=st.scanning, pending=st.connecting;
        bool valid=v.index>=0 && v.index<st.count;
        ble_addr_t addr={0};
        if(valid) addr=addresses[v.index];
        if((v.cmd==BT_OFF || v.cmd==BT_DROP) && pending){
            // Invalidate the attempt before canceling it in the controller.
            ++attempt;selected=-1;st.connecting=false;status("连接已取消");
        }
        if(v.cmd==BT_OFF){
            st.enabled=st.confirm=st.scanning=false;status("蓝牙已关闭");
        }
        GIVE();
        if(!ok){if(v.cmd==BT_OFF) save_enabled(false);continue;}
        bool linked=handle!=BLE_HS_CONN_HANDLE_NONE;
        if(scanning && v.cmd!=BT_SEARCH){
            ble_gap_disc_cancel();TAKE();st.scanning=false;status(v.cmd==BT_OFF?"蓝牙已关闭":"已停止扫描");GIVE();
        }
        switch(v.cmd){
        case BT_OFF:case BT_DROP:
            if(linked) close_link(handle,ticket,v.cmd==BT_OFF?"蓝牙已关闭":"已断开");
            if(pending) ble_gap_conn_cancel();
            if(v.cmd==BT_OFF) save_enabled(false);
            break;
        case BT_SEARCH:{
            if(linked||pending||scanning) break;
            if(bond_records(NULL,NULL,true)<0){
                TAKE();status("绑定信息读取失败");GIVE();break;
            }
            struct ble_gap_disc_params p={.filter_duplicates=1,.itvl=0x0080,.window=0x0030};
            TAKE();st.scanning=true;status("正在扫描 · 10 秒");GIVE();
            if(ble_gap_disc(own_type,10000,&p,gap,NULL)){
                TAKE();st.scanning=false;status("扫描失败，请重试");GIVE();
            }
            break;
        }
        case BT_LINK:{
            if(!valid||linked||pending) break;
            bool known;
            int n=bond_records(&addr,&known,false);
            if(n<0 || (!known && n>=CONFIG_BT_NIMBLE_MAX_BONDS)){
                TAKE();status(n<0?"绑定信息读取失败":"绑定已满，请先忘记旧设备");GIVE();break;
            }
            TAKE();
            if(!synced || !st.enabled || v.index>=st.count || ble_addr_cmp(&addr,&addresses[v.index])){
                GIVE();break;
            }
            if(!++attempt) ++attempt;
            ticket=(void*)attempt;
            selected=v.index;st.connecting=true;status("正在连接");
            GIVE();
            if(ble_gap_connect(own_type,&addr,10000,NULL,gap,ticket)){
                TAKE();
                if((uintptr_t)ticket==attempt && st.connecting){
                    st.connecting=false;selected=-1;status("连接失败");
                }
                GIVE();
            }
            break;
        }
        case BT_FORGET:{
            if(!valid||linked||pending) break;
            int rc=ble_gap_unpair(&addr);
            bool still_saved;
            int n=bond_records(&addr,&still_saved,true);
            TAKE();
            status(n<0?"无法核对绑定信息":rc || still_saved?"未能移除绑定":"已忘记设备");
            GIVE();
            break;
        }
        case BT_ACCEPT:case BT_REJECT:{
            TAKE();
            bool valid_prompt=current(handle,ticket) && st.confirm && v.challenge==challenge;
            // Leaving the details page submits a rejection without a peer index.
            // Only the linked peer may affirm the exact challenge shown on screen.
            if(!valid_prompt || (v.cmd==BT_ACCEPT && v.index!=selected)){GIVE();break;}
            st.confirm=false;secure=false;status("正在确认配对");
            GIVE();
            if(v.cmd==BT_REJECT){
                close_link(handle,ticket,"已取消配对");
            }else{
                struct ble_sm_io io={.action=BLE_SM_IOACT_NUMCMP,.numcmp_accept=1};
                if(ble_sm_inject_io(handle,&io)) close_link(handle,ticket,"确认失败，请重新连接");
            }
            break;
        }
        default:break;
        }
    }
}
void qg_ble_init(void){
    lock=xSemaphoreCreateMutex();
    if(!lock) return;
    msgs=xQueueCreate(5,sizeof(command_t));
    if(!msgs || xTaskCreate(run,"qg_ble",5120,NULL,3,NULL)!=pdPASS){msgs=NULL;status("蓝牙资源不足");return;}
    uint8_t on=0;
    nvs_handle_t n;
    esp_err_t rc=nvs_open("qg_ble",NVS_READONLY,&n);
    if(rc==ESP_OK){
        rc=nvs_get_u8(n,"enabled",&on);nvs_close(n);
    }
#ifdef QG_DIAGNOSTICS
    on=0; // diagnostic_tick starts Wi-Fi first, then exercises BLE separately.
#endif
    if(rc==ESP_OK && on) qg_ble_request(BT_ON,0);
    else if(rc!=ESP_OK && rc!=ESP_ERR_NVS_NOT_FOUND){TAKE();status("蓝牙设置读取失败");GIVE();}
}
