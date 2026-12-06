#ifndef GSM_H
#define GSM_H

#include <include/printf/types.h>

#define GSM_MAX_CALLS   4
#define GSM_IMEI_LEN    16
#define GSM_IMSI_LEN    16
#define GSM_NUMBER_LEN  32

typedef enum {
    GSM_STATE_UNINIT,
    GSM_STATE_INIT,
    GSM_STATE_READY,
    GSM_STATE_NEED_PIN,
    GSM_STATE_NO_SIM,
    GSM_STATE_ERROR,
} gsm_state_t;

typedef enum {
    GSM_CALL_STATE_IDLE,
    GSM_CALL_STATE_DIALING,
    GSM_CALL_STATE_RINGING,
    GSM_CALL_STATE_ACTIVE,
    GSM_CALL_STATE_HELD,
    GSM_CALL_STATE_DISCONNECTING,
} gsm_call_state_t;

typedef enum {
    GSM_CALL_TYPE_VOICE,
    GSM_CALL_TYPE_DATA,
    GSM_CALL_TYPE_FAX,
} gsm_call_type_t;

typedef struct {
    uint8_t          used;
    uint8_t          call_id;
    gsm_call_state_t state;
    gsm_call_type_t  type;
    char             number[GSM_NUMBER_LEN];
    uint32_t         duration_sec;
} gsm_call_t;

typedef void (*gsm_call_state_cb)(uint8_t call_id, gsm_call_state_t state,
                                  const char *number);
typedef void (*gsm_sms_cb)(const char *number, const char *message);
typedef void (*gsm_ussd_cb)(const char *result);
typedef void (*gsm_net_cb)(uint8_t registered);
typedef void (*gsm_signal_cb)(uint8_t strength);

void gsm_init(void);
void gsm_poll(void);
gsm_state_t gsm_get_state(void);
void gsm_set_callbacks(gsm_call_state_cb on_call, gsm_sms_cb on_sms,
                       gsm_ussd_cb on_ussd, gsm_net_cb on_net,
                       gsm_signal_cb on_signal);
int gsm_set_pin(const char *pin);
int gsm_dial(const char *number);
int gsm_answer(uint8_t call_id);
int gsm_hangup(uint8_t call_id);
int gsm_send_sms(const char *number, const char *message);
int gsm_send_ussd(const char *code);
int gsm_get_signal_strength(void);
int gsm_get_battery_percent(void);
int gsm_is_network_registered(void);
int gsm_is_sim_ready(void);
const char *gsm_get_imei(void);
const char *gsm_get_imsi(void);
const char *gsm_get_own_number(void);
gsm_call_t *gsm_get_calls(void);
uint8_t gsm_get_active_call_count(void);

#endif
