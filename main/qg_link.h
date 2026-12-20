#pragma once
#include "qg_pulse.h"
#include <stdbool.h>

// Driver owns all secrets and transport state. Only the UI consumes samples.
void qg_link_init(void);
void qg_link_page(uint8_t app, const char *ip);
bool qg_link_pending(void);
bool qg_link_paired(void);
bool qg_link_wifi(void);
enum { LINK_APPROVE=1, LINK_CANCEL, LINK_TOGGLE, LINK_FORGET };
void qg_link_action(int action);
bool qg_link_fetch(qg_sample_t *sample, uint8_t *link);
void qg_link_finish(bool displayed);
#ifdef QG_PULSE_TEST
int qg_link_test_cmd(void);
#endif
