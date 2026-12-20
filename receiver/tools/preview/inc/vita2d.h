#pragma once
#define RGBA8(r,g,b,a) ((((a)&0xFF)<<24) | (((b)&0xFF)<<16) | (((g)&0xFF)<<8) | (((r)&0xFF)<<0))
typedef struct vita2d_pgf vita2d_pgf; typedef struct vita2d_texture vita2d_texture;
int vita2d_init(void); void vita2d_set_clear_color(unsigned c); void vita2d_set_vblank_wait(int e);
vita2d_pgf *vita2d_load_default_pgf(void); vita2d_texture *vita2d_load_PNG_file(const char *p);
void vita2d_start_drawing(void); void vita2d_clear_screen(void); void vita2d_end_drawing(void); void vita2d_swap_buffers(void);
void vita2d_draw_rectangle(float x,float y,float w,float h,unsigned c); void vita2d_draw_line(float,float,float,float,unsigned);
void vita2d_draw_fill_circle(float x,float y,float r,unsigned c); void vita2d_draw_texture_scale(vita2d_texture*,float,float,float,float);
int vita2d_pgf_draw_text(vita2d_pgf*,int,int,unsigned,float,const char*); int vita2d_pgf_text_width(vita2d_pgf*,float,const char*);
void vita2d_free_texture(vita2d_texture*); void vita2d_free_pgf(vita2d_pgf*); int vita2d_fini(void);
