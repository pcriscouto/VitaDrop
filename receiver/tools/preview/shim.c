#include <stdint.h>
#include "server.h"
#include <psp2/ctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vita2d.h>
static int frame; static uint64_t clock_ms = 100000; static FILE *out; static const char *scene;
static int is(const char *s){ return !strcmp(scene, s); }
int vita2d_init(void){ scene = getenv("SCENE"); return 0; }
void vita2d_set_clear_color(unsigned c){} void vita2d_set_vblank_wait(int e){}
vita2d_pgf *vita2d_load_default_pgf(void){ return (vita2d_pgf*)1; }
vita2d_texture *vita2d_load_PNG_file(const char *p){ return (vita2d_texture*)(intptr_t)(strstr(p,"logo")?2:1); }
void vita2d_start_drawing(void){ if (frame == 39) out = fopen(getenv("OUT"), "w"); }
void vita2d_clear_screen(void){}
#define C(c) (c)&255,((c)>>8)&255,((c)>>16)&255,((c)>>24)&255
void vita2d_draw_rectangle(float x,float y,float w,float h,unsigned c){ if(out) fprintf(out,"R %g %g %g %g %u %u %u %u\n",x,y,w,h,C(c)); }
void vita2d_draw_line(float a,float b,float x,float y,unsigned c){ if(out) fprintf(out,"L %g %g %g %g %u %u %u %u\n",a,b,x,y,C(c)); }
void vita2d_draw_fill_circle(float x,float y,float r,unsigned c){ if(out) fprintf(out,"C %g %g %g %u %u %u %u\n",x,y,r,C(c)); }
void vita2d_draw_texture_scale(vita2d_texture*t,float x,float y,float a,float b){ if(!out) return; if(t==(vita2d_texture*)2) fprintf(out,"G %g %g %g\n",x,y,a); else fprintf(out,"T\n"); }
int vita2d_pgf_draw_text(vita2d_pgf*f,int x,int y,unsigned c,float s,const char*t){ if(out) fprintf(out,"X %d %d %g %u %u %u %u %s\n",x,y,s,C(c),t); return 0; }
int vita2d_pgf_text_width(vita2d_pgf*f,float s,const char*t){ int n=0; for(;*t;t++) if((*t&0xc0)!=0x80) n++; return (int)(n*s*9.6f); }
void vita2d_end_drawing(void){}
void vita2d_swap_buffers(void){ frame++; clock_ms += 50; if (out) { fclose(out); exit(0); } }
void vita2d_free_texture(vita2d_texture*t){} void vita2d_free_pgf(vita2d_pgf*f){} int vita2d_fini(void){return 0;}
int sceCtrlSetSamplingMode(int m){return 0;}
int sceCtrlPeekBufferPositive(int p, SceCtrlData*d, int n){ d->buttons = (is("folder") && frame==3) ? SCE_CTRL_SQUARE : 0; return 0; }
int sceKernelPowerTick(int t){return 0;} int sceKernelExitProcess(int c){exit(c);}
int scePowerGetBatteryLifePercent(void){return 72;} int scePowerIsBatteryCharging(void){return 0;}
int scePowerSetArmClockFrequency(int f){(void)f;return 0;} int scePowerSetBusClockFrequency(int f){(void)f;return 0;} int scePowerSetGpuXbarClockFrequency(int f){(void)f;return 0;}
/* platform */
uint64_t vd_now_ms(void){ return clock_ms + (is("visit") && frame > 5 ? 20000 : 0); } void vd_sleep_ms(unsigned m){} void vd_error_reset(void){}
int vd_last_error(void){return 0x80410101;} const char *vd_last_operation(void){return "sceNetCtlInit";}
int vd_network_init(void){ return 0; }
int vd_ip_address(char o[16]){ strcpy(o, is("boot") ? "0.0.0.0" : "192.168.31.30"); return 0; }
int vd_free_space(const char *p, uint64_t *b){ *b = 18600000000ull; return 0; }
int vd_file_type(const char *p){ return strstr(p, ".suprx") ? (is("blocked") ? 2 : 0) : 1; }
struct VDDirectory { int i; };
VDDirectory *vd_directory_open(const char *p){ return calloc(1,sizeof(VDDirectory)); }
int vd_directory_next(VDDirectory *d, VDDirEntry *e){ const char *n[]={"VitaDrop","retroarch","Jogos","Emuladores","Backups","savedata"}; if(d->i>=6) return 0; strcpy(e->name,n[d->i++]); e->directory=1; e->size=0; return 1; }
void vd_directory_close(VDDirectory *d){ free(d); }
/* core link and Bonjour: the "ready" scene shows the doorbell as active */
#include "infrastructure/core_link.h"
#include "infrastructure/mdns.h"
bool core_link_ready(void){ return is("ready") || is("visit"); }
bool core_link_armed(void){ return false; } int core_link_arm(void){ return 0; }
bool core_link_take_ring(void){ return is("visit"); }
bool server_listener_lost(Server *s){ return false; }
Mdns *mdns_start(const char f[65],uint16_t p,uint16_t m,const char *i){ return NULL; } void mdns_stop(Mdns *m){}
int sceIoMkdir(const char *p,int m){ return 0; }
/* server */
static int dummy;
Server *server_create(const ServerOptions *o,StartupDiagnostic *d){
  if (is("boot")) return NULL; return (Server*)&dummy; }
void server_run(Server *s){} void server_stop(Server *s){} void server_destroy(Server *s){}
void server_decide(Server *s,bool a){} int server_refresh_pair(Server *s){return 0;} bool server_idle(Server *s){return true;}
int server_move_last(Server *s,const char *i,const char *d){return 200;}
void server_snapshot(Server *s, Snapshot *v){
  memset(v,0,sizeof *v); strcpy(v->ip,"192.168.31.30"); v->port=53481; v->paired=1; v->session_active=1;
  strcpy(v->filename,"Lunar Valley.vpk"); strcpy(v->transfer_id,"0123456789abcdef0123456789abcdef");
  strcpy(v->destination,"ux0:/data/VitaDrop/Jogos"); v->size=512000000; strcpy(v->message,"Recebendo arquivo");
  if (is("unpaired")) { v->phase=VD_READY; v->paired=0; v->session_active=0; v->filename[0]=0;
    strcpy(v->qr,"vitadrop://pair?host=192.168.31.30&port=53481&fp=8b54fb9bcf4d5a7078028e0520acddefb7900b3e66fec7f7175bb5b7d85ccdca&secret=8b54fb9bcf4d5a7078028e0520acddefb7900b3e66fec7f7175bb5b7d85ccdca&v=1"); strcpy(v->message,"Pronto para receber"); }
  else if (is("paired")) { v->phase=VD_READY; v->paired=1; v->session_active=0; v->filename[0]=0; strcpy(v->message,"Pronto para receber"); }
  else if (is("ready") || is("visit") || is("blocked")) { v->phase=VD_READY; v->filename[0]=0; strcpy(v->message,"Pronto para receber"); }
  else if (is("receiving")) { v->phase=VD_RECEIVING; v->offset=327700000ull - (uint64_t)(40-frame)*200000ull; }
  else if (is("checking")) { v->phase=VD_RECEIVING; v->offset=0; v->verifying=1; v->verify_total=1073741824ull; v->verify_done=(uint64_t)frame*9000000ull+300000000ull; strcpy(v->filename,"VitaDrop-benchmark-1GiB.bin"); strcpy(v->message,"Conferindo arquivo no Vita"); }
  else if (is("verifying")) { v->phase=VD_RECEIVING; v->offset=v->size; strcpy(v->message,"Verificando integridade..."); }
  else if (is("install") || is("replace")) { v->phase=VD_INSTALL_REQUEST; v->filename[0]=0; v->confirmation_expiry_ms=clock_ms+74000;
    strcpy(v->app_title, "RetroArch"); strcpy(v->app_id, "RETROVITA"); v->install_total=412000000; v->app_replaces=is("replace"); v->app_full_access=is("replace"); }
  else if (is("installing")) { v->phase=VD_INSTALLING; strcpy(v->app_title, "RetroArch"); v->install_total=412000000; v->install_done=251000000; }
  else if (is("done")||is("folder")) { v->phase=VD_DONE; v->offset=v->size; strcpy(v->message,"Arquivo recebido"); }
  else if (is("error")) { v->phase=VD_ERROR; v->offset=180000000; strcpy(v->message,"Envio interrompido. Pode retomar."); }
  else if (is("session")) { v->phase=VD_SESSION_REQUEST; v->session_active=0; v->filename[0]=0; v->confirmation_expiry_ms=clock_ms+62000; }
  else if (is("pair")) { v->phase=VD_PAIR_REQUEST; v->session_active=0; v->paired=0; v->filename[0]=0; v->confirmation_expiry_ms=clock_ms+71000; }
}
