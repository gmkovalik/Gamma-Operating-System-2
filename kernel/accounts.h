#pragma once
#include "gamma.h"

#define ACCOUNTS_MAX 8
#define NAME_SIZE 25
#define PASSWORD_MIN 8

bool accounts_load(void);
bool accounts_same_disk(void);
int accounts_count(void);
const char *account_name(int i);
bool account_rules(int i);
int account_number(void);
const char *account_now(void);
bool account_may_manage(void);
const char *account_enter(int i, const char *password);
const char *account_add(const char *name, const char *password, bool manager);
const char *account_password(const char *old, const char *fresh);
const char *account_remove(const char *name, const char *password);
void account_leave(void);

bool login_start(void);
bool login_shown(void);
void login_lock(void);
void login_leave(void);
void login_paint(void);
void login_key(key_t k);
void login_mouse(int x, int y, int pressed, int released);
void login_idle(u64 quiet_ms);

void accounts_paint(window_t *w, rect_t c);
void accounts_mouse(window_t *w, rect_t c, int ev, int x, int y);

void app_account(int form);
enum { FORM_ENTER, FORM_FIRST, FORM_ADD, FORM_PASSWORD, FORM_REMOVE };
