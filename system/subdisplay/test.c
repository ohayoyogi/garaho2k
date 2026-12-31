// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include <stdarg.h>
#include <assert.h>
#include <unistd.h>
static int fake_ioctl(int fd,unsigned long op,...);
static long test_syscall(long op,int dirfd,const char *path,const void *how,size_t size);
#define ioctl fake_ioctl
#define syscall test_syscall
#define main daemon_main
#include "subdisplay.c"
#undef main
#undef syscall
#undef ioctl
static int openat2_error;
static long test_syscall(long op,int dirfd,const char *path,const void *how,size_t size){
 assert(op==SYS_openat2);
 if(openat2_error){errno=openat2_error;return -1;}
 return syscall(op,dirfd,path,how,size);
}
static int calls;
static unsigned long expected;
static int desired;
static int fail_ioctl;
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
 else if(op==DRM_IOCTL_MODE_GETRESOURCES){
 struct drm_mode_card_res *r=va_arg(ap,struct drm_mode_card_res *);
 /* Model kernel put_user: nonzero capacity with a NULL array faults. */
 if((r->count_encoders&&!r->encoder_id_ptr)||(r->count_fbs&&!r->fb_id_ptr)||
    (r->count_crtcs&&!r->crtc_id_ptr)||(r->count_connectors&&!r->connector_id_ptr)){
 va_end(ap);errno=EFAULT;return -1;
 }
 if(r->count_crtcs)*(uint32_t *)(uintptr_t)r->crtc_id_ptr=42;
 if(r->count_connectors)*(uint32_t *)(uintptr_t)r->connector_id_ptr=23;
 r->count_crtcs=1;r->count_connectors=1;r->count_encoders=1;r->count_fbs=1;
 }else assert(0);
 va_end(ap);if(fail_ioctl){errno=EIO;return -1;}return 0;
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
 assert(calls==7);
 expected=DRM_IOCTL_MODE_GETRESOURCES;
 struct drm_mode_card_res r={0};assert(!fake_ioctl(123,expected,&r));
 assert(fake_ioctl(123,expected,&r)==-1&&errno==EFAULT);
 uint32_t cs[8],os[8];assert(!resources(123,cs,os));assert(cs[0]==42&&os[0]==23);
 assert(capacity("")==-1&&capacity(" ")==-1&&capacity("101")==-1);
 assert(capacity("0")==0&&capacity("100")==100&&capacity("12junk")==-1);
 char dir[]="/tmp/subdisplay-test-XXXXXX";assert(mkdtemp(dir));
 char link[256];snprintf(link,sizeof link,"%s/driver",dir);
 assert(!symlink("../../drivers/msm",link));assert(!paneldriver(link));assert(!unlink(link));
 assert(!symlink("../../drivers/simpledrm",link));assert(!paneldriver(link));assert(!unlink(link));
 assert(!symlink("../../drivers/ld7032",link));assert(paneldriver(link));assert(!unlink(link));
 char ini[256];snprintf(ini,sizeof ini,"%s/shell.ini",dir);
 FILE *f=fopen(ini,"w");assert(f);
 assert(fputs("[power]\r\nsuspend-on-close = 38 \r\nsuspend-on-close =  \r\n[other]\nsuspend-on-close=0\n",f)>=0);
 assert(!fclose(f));
 uid_t uid=getuid(),wrong_uid=uid==0?1:0;
 char owner[32];snprintf(owner,sizeof owner,"%lu",(unsigned long)uid);
 assert(!setenv("KYF31_SHELL_INI",ini,1));assert(!setenv("KYF31_SHELL_INI_UID",owner,1));
 assert(lidsleep()==38);
 assert(!unsetenv("KYF31_SHELL_INI"));assert(!unsetenv("KYF31_SHELL_INI_UID"));
 assert(read_lidsleep(ini,&wrong_uid)<0);
 assert(!symlink(ini,link));assert(read_lidsleep(link,&uid)<0);assert(!unlink(link));
 assert(!symlink(".",link));
 char alias[256];snprintf(alias,sizeof alias,"%s/driver/shell.ini",dir);
 struct open_how how={.flags=O_RDONLY,.resolve=RESOLVE_NO_SYMLINKS};
 int probe=syscall(SYS_openat2,AT_FDCWD,ini,&how,sizeof how);
 if(probe>=0){close(probe);assert(read_lidsleep(alias,&uid)<0);}
 else assert(errno==ENOSYS);
 openat2_error=EPERM;assert(read_lidsleep(ini,&uid)<0);
 openat2_error=ENOSYS;assert(read_lidsleep(alias,&uid)==38);
 openat2_error=0;assert(!unlink(link));
 assert(!linkat(AT_FDCWD,ini,AT_FDCWD,link,0));
 assert(read_lidsleep(ini,&uid)<0);assert(!unlink(link));
 assert(!mkfifo(link,0600));assert(read_lidsleep(link,&uid)<0);assert(!unlink(link));
 assert(read_lidsleep(dir,&uid)<0);
 int fd=open(ini,O_WRONLY);assert(fd>=0);assert(!ftruncate(fd,64*1024+1));
 assert(read_lidsleep(ini,&uid)<0);assert(!unlink(ini));assert(!rmdir(dir));
 sigset_t blocked,previous;sigemptyset(&blocked);sigaddset(&blocked,SIGTERM);
 assert(!sigprocmask(SIG_BLOCK,&blocked,&previous));
 struct sigaction sa={.sa_handler=sigstop};sigemptyset(&sa.sa_mask);assert(!sigaction(SIGTERM,&sa,NULL));
 /* Deliver in the former gap before sleeping: ppoll must wake immediately. */
 assert(!raise(SIGTERM));assert(!stop);
 assert(wait_events(NULL,0,60000,&previous)==-1&&errno==EINTR&&stop);
 stop=0;int delay=1;d=(struct display){.fd=fd};
 expected=FBIOBLANK;desired=0;fail_ioctl=1;
 assert(power(&d,0)==-1&&errno==EIO);
 assert(!raise(SIGTERM));retry_display(&d,&delay,&previous);
 assert(d.fd==-1&&delay==2&&stop);fail_ioctl=0;
 assert(!sigprocmask(SIG_SETMASK,&previous,NULL));
 /* Power supplies by type (KYF31 smb1357, KYF39 smb347-usb) */
 {char ps[]="/tmp/subdisplay-ps-XXXXXX";assert(mkdtemp(ps));char p[512];
  const char *files[][3]={{"pm8916-bms-vm","type","Battery"},{"pm8916-bms-vm","capacity","64"},
   {"pm8916-bms-vm","status","Discharging"},{"smb347-usb","type","USB"},{"smb347-usb","status","Charging"}};
  for(size_t i=0;i<sizeof files/sizeof *files;i++){
   snprintf(p,sizeof p,"%s/%s",ps,files[i][0]);mkdir(p,0755);
   snprintf(p,sizeof p,"%s/%s/%s",ps,files[i][0],files[i][1]);FILE *f=fopen(p,"w");assert(f);fprintf(f,"%s\n",files[i][2]);fclose(f);}
  setenv("BANANUI_POWER_SUPPLY_DIR",ps,1);assert(battery()==64);assert(charging()==1);
  snprintf(p,sizeof p,"%s/smb347-usb/status",ps);FILE *f=fopen(p,"w");assert(f);fputs("Not charging\n",f);fclose(f);assert(charging()==0);
  snprintf(p,sizeof p,"%s/pm8916-bms-vm/present",ps);f=fopen(p,"w");assert(f);fputs("0\n",f);fclose(f);assert(battery()==-1);
  setenv("BANANUI_POWER_SUPPLY_DIR","/nonexistent",1);assert(battery()==-1&&charging()==0);unsetenv("BANANUI_POWER_SUPPLY_DIR");
  char cmd[600];snprintf(cmd,sizeof cmd,"rm -rf %s",ps);assert(!system(cmd));}
/* The way up, from the phone's profile */
 {char ini2[]="/tmp/subdisplay-dev-XXXXXX";int f2=mkstemp(ini2);assert(f2>=0);close(f2);
  const struct{const char *text;int want;}c[]={{"[display]\nsubdisplay=true\nsubdisplay-rotation=180\n",180},
   {"[display]\nsubdisplay=true\n",0},{"[display]\r\nsubdisplay-rotation=180\r\n",180},{"[display]\nsubdisplay-rotation=90\n",0},
   {"[parts]\nsubdisplay-rotation=180\n",0},{"[display]\nsubdisplay-rotation=180\n[parts]\ntv=false\n",180}};
  for(size_t i=0;i<sizeof c/sizeof *c;i++){FILE *f=fopen(ini2,"w");assert(f);fputs(c[i].text,f);fclose(f);assert(read_rotation(ini2)==c[i].want);}
  assert(!unlink(ini2));assert(read_rotation(ini2)==0);
  uint8_t up[H][W];upside_down=0;render(1794394800+9*3600,87,1);memcpy(up,image,sizeof up);
  upside_down=1;render(1794394800+9*3600,87,1);
  for(int y=0;y<H;y++)for(int x=0;x<W;x++)assert(image[y][x]==up[H-1-y][W-1-x]);
  upside_down=0;}
 puts("PASS: rotation from the profile, picture turned by 180 degrees");
 puts("PASS: shell.ini override, owner, links, openat2 fallback, regular file and size checks");
 puts("PASS: resources NULL EFAULT regression, capacity, driver selection, pending SIGTERM, retry release");
 puts("PASS: CRTC on/off, fb blank, lid state, padded pitch, dirty framebuffer");
 puts("PASS: battery and charger found by power supply type");return 0;
}
