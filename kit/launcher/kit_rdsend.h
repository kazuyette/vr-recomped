/* kit_rdsend: sends a RecompDroid game pack (.rdpack) to the phone over the local network.
   On the phone: RecompDroid > Add a game > Receive from the PC; the user accepts the pack there.
   Link with -lws2_32 (and -lcomctl32 for krs_send_dialog). */
#ifndef KIT_RDSEND_H
#define KIT_RDSEND_H
#ifdef __cplusplus
extern "C" {
#endif

enum { KRS_OK, KRS_FAIL, KRS_NOTFOUND, KRS_REFUSED, KRS_ABORTED };      /* results */
enum { KRS_SEARCH, KRS_ASK, KRS_SEND };                                   /* stages reported to the callback */

/* stage: KRS_SEARCH (phone = ""), KRS_ASK, KRS_SEND (done / total bytes); phone = its name, UTF-8. Called from the
   sending thread. */
typedef void (*krs_cb)(void *ud, int stage, const char *phone, unsigned long long done, unsigned long long total);

/* Blocking: finds the phone, offers the pack (name shown on the phone), sends it, waits for the install.
   pack, name: UTF-8. phone (out): the phone's name. msg (out): the installed game's name (KRS_OK) or the error
   (KRS_FAIL). Returns KRS_*. Calls WSAStartup / WSACleanup itself. */
int krs_send(const char *pack, const char *name, krs_cb cb, void *ud, char *phone, int pn, char *msg, int mn);

/* Stops a krs_send running in another thread (it returns KRS_ABORTED). */
void krs_abort(void);

/* Modal window (text, progress bar, Cancel) around krs_send, in the language of the system (English / French).
   result (out): the final message to show, UTF-8. Returns KRS_*. For front ends that have no status line. */
#ifdef _WINDOWS_
int krs_send_dialog(HWND owner, const char *pack, const char *name, char *result, int rn);
#endif

#ifdef __cplusplus
}
#endif
#endif
