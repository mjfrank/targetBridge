#ifndef TB_PAIRING_UI_H
#define TB_PAIRING_UI_H

/* The small window with the code a new Mac has to enter. It appears in every
 * app mode, also when the Receiver has no window, and never takes the
 * keyboard from the app in front. */

/* Cheap to call on every pass of the main loop: only acts on a change. */
void tb_pairing_ui_show(const char *mac_name, const char *code);
void tb_pairing_ui_hide(void);

/* 1 once after Cancel was pressed. */
int  tb_pairing_ui_take_cancel(void);

/* Asks before a Mac is removed. Returns 1 for yes. */
int  tb_pairing_ui_confirm_removal(const char *mac_name);

#endif
