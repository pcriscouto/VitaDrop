#ifndef VITADROP_SESSION_H
#define VITADROP_SESSION_H
#include <stdbool.h>
typedef struct {
  bool authorized;
} ManagementSession;
void session_authorize(ManagementSession *session);
void session_revoke(ManagementSession *session);
bool session_is_authorized(const ManagementSession *session);
#endif
