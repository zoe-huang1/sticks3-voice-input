#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/** Button event types posted to the event queue */
typedef enum {
    BTN_EVT_SHORT_PRESS,       // Front button short press -> Enter key
    BTN_EVT_FRONT_DOUBLE_CLICK,// Front button double click -> clear BLE pairing
    BTN_EVT_LONG_PRESS_START,  // Front button long press -> start recording
    BTN_EVT_LONG_PRESS_END,    // Front button release after long press -> stop recording
    BTN_EVT_SINGLE_CLICK,      // Side button single click -> Down arrow
    BTN_EVT_DOUBLE_CLICK,      // Side button double click -> Esc
    BTN_EVT_SIDE_LONG_PRESS_START, // Side button long press -> hold Down arrow
    BTN_EVT_SIDE_LONG_PRESS_END,   // Side button release after long press -> release Down arrow
} btn_event_type_t;

typedef struct {
    btn_event_type_t type;
    uint32_t timestamp_ms;
} btn_event_t;

/** Queue that receives button events (created by button_task_init) */
extern QueueHandle_t button_event_queue;

/** Initialize GPIO, ISR, and button task (priority 6) */
void button_task_init(void);
