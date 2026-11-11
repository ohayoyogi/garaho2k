// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include <stdarg.h>
#include <assert.h>
static int fake_ioctl(int fd,unsigned long op,...);
#define ioctl fake_ioctl
#define main daemon_main
#include "subdisplay.c"
#undef main
#undef ioctl
static int calls;
static unsigned long expected;
static int desired;
static int fake_ioctl(int fd,unsigned long op,...) {
 (void)fd;assert(op==expected);calls++;
 va_list ap;va_start(ap,op);
 if(op==DRM_IOCTL_MODE_SETCRTC){struct drm_mode_crtc *c=va_arg(ap,struct drm_mode_crtc *);
 assert(c->crtc_id==42);assert(c->mode_valid==(unsigned)desired);
 if(desired){assert(c->fb_id==17);assert(c->count_connectors==1);assert(*(uint32_t *)(uintptr_t)c->set_connectors_ptr==23);}
 else assert(c->fb_id==0&&c->count_connectors==0);
 }else if(op==FBIOBLANK)assert(va_arg(ap,int)==(desired?FB_BLANK_UNBLANK:FB_BLANK_POWERDOWN));
 else if(op==EVIOCGSW(sizeof(unsigned long))){unsigned long *bits=va_arg(ap,unsigned long *);*bits=desired?1UL<<SW_LID:0;}
 else if(op==DRM_IOCTL_MODE_DIRTYFB){struct drm_mode_fb_dirty_cmd *c=va_arg(ap,struct drm_mode_fb_dirty_cmd *);assert(c->fb_id==17);}
 else assert(0);
 va_end(ap);return 0;
}
int main(void){
 struct display d={.fd=123,.drm=1,.crtc=42,.conn=23,.fb=17};
 expected=DRM_IOCTL_MODE_SETCRTC;desired=0;assert(!power(&d,0)&&!d.on);desired=1;assert(!power(&d,1)&&d.on);
 d.drm=0;expected=FBIOBLANK;desired=0;assert(!power(&d,0)&&!d.on);desired=1;assert(!power(&d,1)&&d.on);
 expected=EVIOCGSW(sizeof(unsigned long));int closed;desired=0;assert(!lidstate(123,&closed)&&!closed);desired=1;assert(!lidstate(123,&closed)&&closed);
 uint32_t pixels[H][W+4];memset(pixels,0x5a,sizeof pixels);d.map=pixels;d.pitch=sizeof pixels[0];d.drm=1;
 render(0,100,1);expected=DRM_IOCTL_MODE_DIRTYFB;assert(!present(&d));
 for(int y=0;y<H;y++){for(int x=0;x<W;x++)assert(pixels[y][x]==(image[y][x]?0xffffffu:0));for(int x=W;x<W+4;x++)assert(pixels[y][x]==0x5a5a5a5a);}
 uint8_t saved[H][W];
 render(15*3600+9*3600,0,0);memcpy(saved,image,sizeof saved);
 memset(image,0,sizeof image);text(34,0,"00:00",2);text(34,17,"1970-01-02",1);text(34,28,"BAT 0% ",1);
 assert(!memcmp(saved,image,sizeof saved));
 assert(calls==7);puts("PASS: CRTC on/off, fb blank, lid state, padded pitch, dirty framebuffer");return 0;
}
