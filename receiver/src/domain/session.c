#include "session.h"
void session_authorize(ManagementSession *session) { session->authorized = true; }
void session_revoke(ManagementSession *session) { session->authorized = false; }
bool session_is_authorized(const ManagementSession *session) {
  return session->authorized;
}
