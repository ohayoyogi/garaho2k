// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/netlink.h>
#include <linux/openat2.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <drm.h>
#include <drm_mode.h>
#define W 128
#define H 36
static uint8_t image[H][W];
static volatile sig_atomic_t stop;
static void sigstop(int s) { (void)s; stop=1; }
/* Original 5x7 glyphs, rows encoded from left (bit 4) to right. */
static const char chars[]="0123456789:-/%+?BAT ";
static const uint8_t font[][7]={
{14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
{30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
{14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
{14,17,17,15,1,1,14},{0,4,4,0,4,4,0},{0,0,0,31,0,0,0},
{1,2,2,4,8,8,16},{17,2,4,4,8,16,17},{0,4,4,31,4,4,0},
{14,17,1,2,4,0,4},{30,17,17,30,17,17,30},{14,17,17,31,17,17,17},
{31,4,4,4,4,4,4},{0,0,0,0,0,0,0}};
static void text(int x,int y,const char *s,int scale) {
 for(;*s;s++,x+=6*scale) { const char *p=strchr(chars,*s); int n=p?(int)(p-chars):15;
  for(int r=0;r<7;r++) for(int c=0;c<5;c++) if(font[n][r]&(16>>c))
   for(int a=0;a<scale;a++) for(int b=0;b<scale;b++) {
    int xx=x+c*scale+b,yy=y+r*scale+a;
    if(xx>=0&&xx<W&&yy>=0&&yy<H) image[yy][xx]=255;
   }
 }
}
static int readstr(const char *path,char *buf,size_t n) {
 FILE *f=fopen(path,"r"); if(!f)return -1;
 if(!fgets(buf,n,f)){fclose(f);return -1;} fclose(f);buf[strcspn(buf,"\r\n")]=0;return 0;
}
static int capacity(const char *b) {
 char *end; errno=0; long n=strtol(b,&end,10);
 return errno||end==b||*end||n<0||n>100?-1:(int)n;
}
/* Power supplies by type, not by name: the KYF31 has pm8916-bms-vm and smb1357, the KYF39
   pm8916-bms-vm and smb347-usb. BANANUI_POWER_SUPPLY_DIR replaces the class for tests. */
static const char *supply_dir(void) {
 const char *d=getenv("BANANUI_POWER_SUPPLY_DIR");return d&&*d?d:"/sys/class/power_supply";
}
static int supply(const char *dir,const char *name,const char *attr,char *b,size_t n) {
 char p[512];if(snprintf(p,sizeof p,"%s/%s/%s",dir,name,attr)>=(int)sizeof p)return -1;
 return readstr(p,b,n);
}
/* The first present Battery's capacity. */
static int battery(void) {
 const char *dir=supply_dir();DIR *d=opendir(dir);struct dirent *e;int bat=-1;char b[64];
 while(d&&bat<0&&(e=readdir(d))){
  if(e->d_name[0]=='.'||supply(dir,e->d_name,"type",b,sizeof b)||strcmp(b,"Battery"))continue;
  if(!supply(dir,e->d_name,"present",b,sizeof b)&&!strcmp(b,"0"))continue;
  if(!supply(dir,e->d_name,"capacity",b,sizeof b))bat=capacity(b);
 }
 if(d)closedir(d);
 return bat;
}
/* Any supply reporting Charging: the charger on both phones. */
static int charging(void) {
 const char *dir=supply_dir();DIR *d=opendir(dir);struct dirent *e;int yes=0;char b[80];
 while(d&&!yes&&(e=readdir(d)))
  if(e->d_name[0]!='.'&&!supply(dir,e->d_name,"status",b,sizeof b)&&!strcmp(b,"Charging"))yes=1;
 if(d)closedir(d);
 return yes;
}
static int upside_down;
/* The panel sits the other way up in some phones: turn the finished picture by 180 degrees. */
static void turn(void){
 uint8_t *a=image[0],*b=a+sizeof image-1;
 while(a<b){uint8_t t=*a;*a++=*b;*b--=t;}
}
static void render(time_t now,int bat,int charge) {
 struct tm t; char b[40]; gmtime_r(&now,&t); /* Caller supplies UTC epoch + JST offset. */
 memset(image,0,sizeof image);strftime(b,sizeof b,"%H:%M",&t);text(34,0,b,2);
 strftime(b,sizeof b,"%Y-%m-%d",&t);text(34,17,b,1);
 if(bat<0)snprintf(b,sizeof b,"BAT ?%% %s",charge?"+":"");
 else snprintf(b,sizeof b,"BAT %d%% %s",bat,charge?"+":"");
 text(34,28,b,1);
 if(upside_down)turn();
}
/* Minimal PNG writer: grayscale, zlib stored block, no external codec. */
static uint32_t crc(const uint8_t *p,size_t n) {uint32_t c=~0u;while(n--){c^=*p++;for(int k=0;k<8;k++)c=(c>>1)^(0xedb88320u&-(c&1));}return ~c;}
static void be(uint8_t *p,uint32_t n){p[0]=n>>24;p[1]=n>>16;p[2]=n>>8;p[3]=n;}
static int chunk(FILE *f,const char *type,const uint8_t *p,size_t n){
 uint8_t buf[H*(W+1)+32];be(buf,n);memcpy(buf+4,type,4);memcpy(buf+8,p,n);be(buf+8+n,crc(buf+4,n+4));return fwrite(buf,1,n+12,f)==n+12?0:-1;
}
static int png(const char *path){
 FILE *f=fopen(path,"wb");if(!f)return -1;uint8_t ih[13]={0},z[H*(W+1)+11];
 be(ih,W);be(ih+4,H);ih[8]=8;size_t n=H*(W+1);z[0]=0x78;z[1]=1;z[2]=1;z[3]=n;z[4]=n>>8;z[5]=~n;z[6]=(~n)>>8;
 uint32_t a=1,b=0;for(int y=0;y<H;y++){z[7+y*(W+1)]=0;memcpy(z+8+y*(W+1),image[y],W);}
 for(size_t i=7;i<n+7;i++){a=(a+z[i])%65521;b=(b+a)%65521;}be(z+n+7,(b<<16)|a);
 int r=fwrite("\211PNG\r\n\032\n",1,8,f)!=8;
 r|=chunk(f,"IHDR",ih,13);r|=chunk(f,"IDAT",z,n+11);r|=chunk(f,"IEND",ih,0);r|=fclose(f);return r?-1:0;
}
struct display {int fd,drm,on;uint32_t crtc,conn,fb,handle,pitch;size_t size;void *map;struct drm_mode_modeinfo mode;};
static int power(struct display *d,int on){
 int r;if(d->drm){struct drm_mode_crtc c={0};c.crtc_id=d->crtc;
 if(on){c.fb_id=d->fb;c.set_connectors_ptr=(uintptr_t)&d->conn;c.count_connectors=1;c.mode=d->mode;c.mode_valid=1;}
 r=ioctl(d->fd,DRM_IOCTL_MODE_SETCRTC,&c);
 }else r=ioctl(d->fd,FBIOBLANK,on?FB_BLANK_UNBLANK:FB_BLANK_POWERDOWN);
 if(!r)d->on=on;
 return r;
}
static void release(struct display *d){
 if(d->fd<0)return;
 if(d->map&&d->map!=MAP_FAILED)munmap(d->map,d->size);
 if(d->drm){if(d->fb)ioctl(d->fd,DRM_IOCTL_MODE_RMFB,&d->fb);
 if(d->handle){struct drm_mode_destroy_dumb x={.handle=d->handle};ioctl(d->fd,DRM_IOCTL_MODE_DESTROY_DUMB,&x);}}
 close(d->fd);memset(d,0,sizeof *d);d->fd=-1;
}
static int paneldriver(const char *path){
 char target[512];ssize_t n=readlink(path,target,sizeof target-1);
 if(n<0)return 0;
 target[n]=0;
 const char *name=strrchr(target,'/');
 return !strcmp(name?name+1:target,"ld7032");
}
static int resources(int fd,uint32_t cs[8],uint32_t os[8]){
 struct drm_mode_card_res r={0};
 if(ioctl(fd,DRM_IOCTL_MODE_GETRESOURCES,&r)||r.count_crtcs>8||r.count_connectors>8||!r.count_crtcs||!r.count_connectors)return -1;
 r.crtc_id_ptr=(uintptr_t)cs;r.connector_id_ptr=(uintptr_t)os;
 /* Only the CRTC and connector arrays have storage. */
 r.count_encoders=0;r.count_fbs=0;
 if(ioctl(fd,DRM_IOCTL_MODE_GETRESOURCES,&r))return -1;
 return 0;
}
static int drmopen(struct display *d,const char *path){
 d->fd=open(path,O_RDWR|O_CLOEXEC);if(d->fd<0)return -1;d->drm=1;
 char name[32]={0};struct drm_version v={.name_len=sizeof(name)-1,.name=name};
 if(ioctl(d->fd,DRM_IOCTL_VERSION,&v)||strcmp(name,"ld7032"))goto fail;
 if(ioctl(d->fd,DRM_IOCTL_SET_MASTER,0))goto fail;
 uint32_t cs[8],os[8];
 if(resources(d->fd,cs,os))goto fail;
 d->crtc=cs[0];d->conn=os[0];struct drm_mode_get_connector c={.connector_id=d->conn};struct drm_mode_modeinfo modes[8];
 if(ioctl(d->fd,DRM_IOCTL_MODE_GETCONNECTOR,&c)||!c.count_modes||c.count_modes>8)goto fail;
 c.modes_ptr=(uintptr_t)modes;c.count_props=0;c.count_encoders=0;
 if(ioctl(d->fd,DRM_IOCTL_MODE_GETCONNECTOR,&c))goto fail;
 d->mode=modes[0];if(d->mode.hdisplay!=W||d->mode.vdisplay!=H)goto fail;
 struct drm_mode_create_dumb b={.width=W,.height=H,.bpp=32};
 if(ioctl(d->fd,DRM_IOCTL_MODE_CREATE_DUMB,&b))goto fail;
 d->handle=b.handle;d->pitch=b.pitch;d->size=b.size;
 struct drm_mode_fb_cmd fb={.width=W,.height=H,.pitch=b.pitch,.bpp=32,.depth=24,.handle=b.handle};
 if(ioctl(d->fd,DRM_IOCTL_MODE_ADDFB,&fb))goto fail;
 d->fb=fb.fb_id;
 struct drm_mode_map_dumb m={.handle=b.handle};if(ioctl(d->fd,DRM_IOCTL_MODE_MAP_DUMB,&m))goto fail;
 d->map=mmap(NULL,d->size,PROT_READ|PROT_WRITE,MAP_SHARED,d->fd,m.offset);if(d->map==MAP_FAILED)goto fail;
 fprintf(stderr,"subdisplay: DRM %s (ld7032)\n",path);return 0;
 fail:release(d);return -1;
}
static int displayopen(struct display *d){
 glob_t g={0};if(!glob("/sys/class/drm/card[0-9]*",0,NULL,&g))for(size_t i=0;i<g.gl_pathc;i++){
 const char *card=strrchr(g.gl_pathv[i],'/')+1;
 if(strspn(card+4,"0123456789")!=strlen(card+4))continue;
 char driver[512],node[128];snprintf(driver,sizeof driver,"%s/device/driver",g.gl_pathv[i]);
 if(!paneldriver(driver))continue;
 snprintf(node,sizeof node,"/dev/dri/%s",card);
 if(!drmopen(d,node)){globfree(&g);return 0;}
 }globfree(&g);
 if(!glob("/dev/fb[0-9]*",0,NULL,&g))for(size_t i=0;i<g.gl_pathc;i++){
 d->fd=open(g.gl_pathv[i],O_RDWR|O_CLOEXEC);if(d->fd<0)continue;
 struct fb_fix_screeninfo f;struct fb_var_screeninfo v;
 if(ioctl(d->fd,FBIOGET_FSCREENINFO,&f)||ioctl(d->fd,FBIOGET_VSCREENINFO,&v)||strncmp(f.id,"ld7032drmfb",16)||v.xres!=W||v.yres!=H||v.bits_per_pixel!=32||v.xoffset||v.yoffset||v.red.offset!=16||v.green.offset!=8||v.blue.offset!=0){release(d);continue;}
 if(f.line_length<W*4||f.smem_len<(size_t)f.line_length*H){release(d);continue;}
 d->pitch=f.line_length;d->size=f.smem_len;d->map=mmap(NULL,d->size,PROT_READ|PROT_WRITE,MAP_SHARED,d->fd,0);
 if(d->map==MAP_FAILED){release(d);continue;}fprintf(stderr,"subdisplay: fbdev %s\n",g.gl_pathv[i]);globfree(&g);return 0;
 }globfree(&g);return -1;
}
static int present(struct display *d){
 for(int y=0;y<H;y++){uint32_t *row=(void *)((char *)d->map+y*d->pitch);for(int x=0;x<W;x++)row[x]=image[y][x]?0xffffff:0;}
 if(d->drm){struct drm_mode_fb_dirty_cmd dirty={.fb_id=d->fb};if(ioctl(d->fd,DRM_IOCTL_MODE_DIRTYFB,&dirty))return -1;}
 return 0;
}
static int lidopen(int *closed){
 glob_t g={0};int fd=-1;if(!glob("/dev/input/event*",0,NULL,&g))for(size_t i=0;i<g.gl_pathc;i++){
 int f=open(g.gl_pathv[i],O_RDONLY|O_NONBLOCK|O_CLOEXEC);if(f<0)continue;unsigned long bits[1]={0};
 if(ioctl(f,EVIOCGBIT(EV_SW,sizeof bits),bits)>=0&&(bits[0]&(1UL<<SW_LID))){
 if(ioctl(f,EVIOCGSW(sizeof bits),bits)>=0){*closed=!!(bits[0]&(1UL<<SW_LID));fd=f;break;}}
 close(f);
 }globfree(&g);return fd;
}
/* The side (manner) key, outside the closed phone: pm8941 RESIN reporting KEY_CAMERA. */
static int sideopen(void){
 glob_t g={0};int fd=-1;if(!glob("/dev/input/event*",0,NULL,&g))for(size_t i=0;i<g.gl_pathc&&fd<0;i++){
 int f=open(g.gl_pathv[i],O_RDONLY|O_NONBLOCK|O_CLOEXEC);if(f<0)continue;char name[64]={0};
 if(ioctl(f,EVIOCGNAME(sizeof name-1),name)>=0&&!strcmp(name,"pm8941_resin"))fd=f;else close(f);
 }globfree(&g);return fd;
}
static int sidepressed(int fd){
 struct input_event e[16];ssize_t n;int down=0;
 while((n=read(fd,e,sizeof e))>0)for(size_t i=0;i<(size_t)n/sizeof e[0];i++)if(e[i].type==EV_KEY&&e[i].code==KEY_CAMERA&&e[i].value==1)down=1;
 return n<0&&errno!=EAGAIN?-1:down;
}
static int fileempty(const char *path){
 char b[8];FILE *f=fopen(path,"r");if(!f)return 1;int empty=!fgets(b,sizeof b,f)||b[0]=='\n';fclose(f);return empty;
}
/* A PC has configured the USB gadget (the debug links are up). */
static int usb_configured(void){
 char b[64];glob_t g={0};int yes=0;
 if(!glob("/sys/class/udc/*/state",0,NULL,&g))for(size_t i=0;i<g.gl_pathc;i++)if(!readstr(g.gl_pathv[i],b,sizeof b)&&!strcmp(b,"configured"))yes=1;
 globfree(&g);return yes;
}
/* Sleep only when nothing needs the system: no PC on the USB gadget (keep the
 * debug links), no camera stream, no kernel wake lock, no /run/kyf31-nosleep. */
static int sleep_allowed(void){
 char b[64];glob_t g={0};int ok=!access("/sys/power/state",W_OK)&&access("/run/kyf31-nosleep",F_OK)&&fileempty("/sys/power/wake_lock");
 if(ok&&!glob("/sys/class/udc/*/state",0,NULL,&g))for(size_t i=0;i<g.gl_pathc;i++)if(!readstr(g.gl_pathv[i],b,sizeof b)&&!strcmp(b,"configured"))ok=0;
 globfree(&g);
 if(ok&&!glob("/proc/[0-9]*/comm",0,NULL,&g))for(size_t i=0;i<g.gl_pathc;i++)if(!readstr(g.gl_pathv[i],b,sizeof b)&&!strncmp(b,"kyf31-pix",9))ok=0;
 globfree(&g);return ok;
}
/* One line per step in the kernel log, so a reset right after a wake shows whether
 * this process got back from the state write (the console keeps it; the kmsg
 * file on /data can lose its tail). The BOOTTIME seconds count across sleeps. */
static int kmsgfd = -2;
static unsigned sleepseq;
static void kmark(const char *what, int r, int err) {
 if (kmsgfd == -2) kmsgfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC | O_NONBLOCK);
 if (kmsgfd < 0) return;
 struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t);
 char l[128];
 int n = snprintf(l, sizeof l, "subdisplay: sleep %u %s r=%d e=%d bt=%lld.%03ld\n",
                  sleepseq, what, r, err, (long long)t.tv_sec, t.tv_nsec / 1000000);
 if (n > 0 && write(kmsgfd, l, (size_t)n) < 0) {}
}
/* s2idle with the wakeup_count handshake: a wake event since the read aborts it. */
static int suspend_now(void){
 sleepseq++; kmark("try", 0, 0);
 char b[32];if(readstr("/sys/power/wakeup_count",b,sizeof b))return -1;
 int fd=open("/sys/power/wakeup_count",O_WRONLY|O_CLOEXEC);if(fd<0)return -1;
 int r=write(fd,b,strlen(b))==(ssize_t)strlen(b)?0:-1;close(fd);if(r)return -1;
 fd=open("/sys/power/state",O_WRONLY|O_CLOEXEC);if(fd<0)return -1;
 r=write(fd,"freeze",6)==6?0:-1;int err=r?errno:0;close(fd);
 kmark("back", r, err); return r;
}
/* Seconds from closing to sleep: [power] suspend-on-close in the UI's shell.ini
 * (the user's file if it exists, else the system one; as bananui-shell reads it).
 * 0 means never; the default is 10. The clock still shows for its first 10 s. */
static int open_shell_ini(const char *path,const uid_t *uid){
 int flags=O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC;
 if(uid){
  /* The UI user controls directory entries as well as the file. */
  struct open_how how={.flags=flags,.resolve=RESOLVE_NO_SYMLINKS};
  int fd=syscall(SYS_openat2,AT_FDCWD,path,&how,sizeof how);
  if(fd>=0||errno!=ENOSYS)return fd;
 }
 return open(path,flags);
}
static int read_lidsleep(const char *path,const uid_t *uid){
 int fd=open_shell_ini(path,uid);if(fd<0)return -1;
 struct stat st;
 if(fstat(fd,&st)||!S_ISREG(st.st_mode)||(uid&&(st.st_uid!=*uid||st.st_nlink!=1))){
  close(fd);return -1;
 }
 char buf[64*1024+1];size_t len=0;ssize_t nread;
 do {
  nread=read(fd,buf+len,sizeof buf-len);
  if(nread>0)len+=(size_t)nread;
 }while((nread>0&&len<sizeof buf)||(nread<0&&errno==EINTR));
 close(fd);
 if(nread<0||len==sizeof buf||memchr(buf,0,len))return -1;
 buf[len]=0;
 int power=0,v=10;char *next=buf,*l;
 while((l=strsep(&next,"\n"))){
  char *k=l+strspn(l," \t");k[strcspn(k,"\r")]=0;
  if(*k=='['){power=!strcmp(k,"[power]");continue;}
  if(!power||strncmp(k,"suspend-on-close",16))continue;
  char *e=k+16+strspn(k+16," \t");if(*e++!='=')continue;
  char *end;errno=0;long n=strtol(e,&end,10);if(end==e)continue;
  if(!errno&&!end[strspn(end," \t")]&&n>=0&&n<=86400)v=(int)n;
 }
 return v;
}
static int lidsleep(void){
 const char *path=getenv("KYF31_SHELL_INI");
 int v=-1;
 if(path&&*path){
  const char *owner=getenv("KYF31_SHELL_INI_UID");
  if(owner&&*owner&&!owner[strspn(owner,"0123456789")]){
   errno=0;unsigned long long n=strtoull(owner,NULL,10);uid_t uid=(uid_t)n;
   if(!errno&&n==uid&&uid!=(uid_t)-1)v=read_lidsleep(path,&uid);
  }
 }else{
  v=read_lidsleep("/data/local/trixie/root/.config/bananui/shell.ini",NULL);
 }
 if(v<0)v=read_lidsleep("/data/local/trixie/etc/bananui/shell.ini",NULL);
 return v>=0?v:10;
}
static int lidstate(int fd,int *closed){unsigned long bits[1]={0};if(ioctl(fd,EVIOCGSW(sizeof bits),bits)<0)return -1;*closed=!!(bits[0]&(1UL<<SW_LID));return 0;}
static int uevent(void){
 int fd=socket(AF_NETLINK,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,NETLINK_KOBJECT_UEVENT);if(fd<0)return -1;
 struct sockaddr_nl a={.nl_family=AF_NETLINK,.nl_groups=1};if(bind(fd,(void *)&a,sizeof a)){close(fd);return -1;}return fd;
}
/* SIGTERM/INT stay blocked except during ppoll's atomic mask swap. */
static int wait_events(struct pollfd *p,nfds_t n,int ms,const sigset_t *mask){
 struct timespec t={.tv_sec=ms/1000,.tv_nsec=(ms%1000)*1000000L};
 return ppoll(p,n,&t,mask);
}
static time_t monotime(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec;}
static void retry_display(struct display *d,int *delay,const sigset_t *mask){
 perror("subdisplay: retry display");
 if(d->fd>=0)power(d,0);
 release(d);wait_events(NULL,0,*delay*1000,mask);
 if(*delay<30)*delay=*delay>15?30:*delay*2;
}
/* [display] subdisplay-rotation (0 or 180) in the phone's profile, which the UI toolkit
 * installs under the name of the device tree's compatible. Anything else is 0. */
static int read_rotation(const char *path){
 FILE *f=fopen(path,"re");if(!f)return 0;
 char l[256];int display=0,v=0;
 while(fgets(l,sizeof l,f)){
  l[strcspn(l,"\r\n")]=0;
  if(*l=='['){display=!strcmp(l,"[display]");continue;}
  if(display&&!strncmp(l,"subdisplay-rotation=",20))v=!strcmp(l+20,"180")?180:0;
 }
 fclose(f);return v;
}
static int rotation(void){
 const char *path=getenv("KYF31_DEVICE_INI");if(path&&*path)return read_rotation(path);
 char c[128],p[256];FILE *f=fopen("/proc/device-tree/compatible","re");if(!f)return 0;
 size_t n=fread(c,1,sizeof c-1,f);fclose(f);c[n]=0;	/* the first of the names, a string of its own */
 if(!n||strchr(c,'/'))return 0;
 snprintf(p,sizeof p,"/data/local/trixie/usr/local/share/bananui/devices/%s.ini",c);
 return read_rotation(p);
}
int main(int argc,char **argv){
 upside_down=rotation()==180;
 if(argc>=3&&!strcmp(argv[1],"--dump")){
 time_t now=argc>3?(time_t)strtoll(argv[3],NULL,10):time(NULL);int bat=argc>4?atoi(argv[4]):battery();int ch=argc>5?atoi(argv[5]):charging();
 render(now+9*3600,bat,ch);if(png(argv[2])){perror("PNG");return 1;}return 0;}
 if(argc!=1){fprintf(stderr,"usage: %s [--dump frame.png [unix-time [battery-percent [charging-0-or-1]]]]\n",argv[0]);return 2;}
 int lock=open("/run/kyf31-subdisplay.lock",O_CREAT|O_RDWR|O_CLOEXEC,0600);
 if(lock<0||flock(lock,LOCK_EX|LOCK_NB)){perror("subdisplay lock");return 1;}
 sigset_t blocked,waitmask;sigemptyset(&blocked);sigaddset(&blocked,SIGTERM);sigaddset(&blocked,SIGINT);
 if(sigprocmask(SIG_BLOCK,&blocked,&waitmask)){perror("sigprocmask");close(lock);return 1;}
 sigdelset(&waitmask,SIGTERM);sigdelset(&waitmask,SIGINT);
 struct sigaction sa={.sa_handler=sigstop};sigemptyset(&sa.sa_mask);sigaction(SIGTERM,&sa,NULL);sigaction(SIGINT,&sa,NULL);
 struct display d={.fd=-1};int closed=0,lid=-1,side=-1,ue=uevent(),rc=0,delay=1,wasclosed=0;
 time_t last=-1,updated=0,nextlid=0,show_until=0,next_sleep=0;int oldbat=-2,oldcharge=-1,nosleep=0,wasusb=usb_configured();
 while(!stop){
 if(d.fd<0){if(displayopen(&d)){retry_display(&d,&delay,&waitmask);continue;}last=-1;}
 time_t mono=monotime();
 if(lid<0&&mono>=nextlid){closed=0;lid=lidopen(&closed);nextlid=mono+5;}
 if(lid>=0&&lidstate(lid,&closed)){close(lid);lid=-1;closed=0;}
 if(side<0)side=sideopen();
 /* Closing shows the clock for a while; the side key brings it back briefly. */
 /* Unplugging USB while closed counts as closing again: the clock shows and
  * suspend-on-close starts over, instead of sleeping at once. */
 int usb=usb_configured();
 if(closed&&(!wasclosed||(wasusb&&!usb))){int t=lidsleep();show_until=mono+10;nosleep=!t;next_sleep=mono+t;}
 wasclosed=closed;wasusb=usb;
 time_t now=time(NULL);int bat=battery(),charge=charging();
 if(!closed||mono>=show_until){
 if((d.on||last==-1)&&power(&d,0)){retry_display(&d,&delay,&waitmask);continue;}
 last=-2;
 if(closed&&!nosleep&&mono>=next_sleep&&sleep_allowed()){
 fprintf(stderr,"subdisplay: suspend\n");
 if(suspend_now())perror("subdisplay: suspend");
 /* CLOCK_MONOTONIC stops in s2idle: give the wake events a moment either way. */
 next_sleep=monotime()+2;continue;
 }
 }else if(!d.on||now/60!=last||((bat!=oldbat||charge!=oldcharge)&&mono-updated>=5)){
 render(now+9*3600,bat,charge);
 if(present(&d)||(!d.on&&power(&d,1))){retry_display(&d,&delay,&waitmask);continue;}
 last=now/60;updated=mono;oldbat=bat;oldcharge=charge;
 }
 delay=1;
 struct pollfd p[3]={{.fd=lid,.events=POLLIN},{.fd=ue,.events=POLLIN},{.fd=side,.events=POLLIN}};
 int showing=closed&&mono<show_until;
 int timeout=showing?(60-(int)(now%60))*1000:closed?30000:60000;
 if(showing&&(show_until-mono)*1000<timeout)timeout=(int)(show_until-mono)*1000;
 if(closed&&!showing&&!nosleep&&next_sleep>mono&&(next_sleep-mono)*1000<timeout)timeout=(int)(next_sleep-mono)*1000;
 if(lid<0)timeout=5000;
 if(closed&&(bat!=oldbat||charge!=oldcharge)&&mono-updated<5){
 int pending=(5-(int)(mono-updated))*1000;if(pending<timeout)timeout=pending;
 }
 int n=wait_events(p,3,timeout,&waitmask);if(n<0){if(errno==EINTR)continue;perror("ppoll");rc=1;break;}
 if(p[0].revents&(POLLERR|POLLHUP|POLLNVAL)){close(lid);lid=-1;continue;}
 if(p[0].revents&POLLIN){struct input_event e[32];while(read(lid,e,sizeof e)>0){} /* Resync also handles SYN_DROPPED. */}
 if(p[1].revents&POLLIN){char b[8192];while(recv(ue,b,sizeof b,0)>0){} /* Compare current values next iteration. */}
 if(p[2].revents&(POLLERR|POLLHUP|POLLNVAL)){close(side);side=-1;}
 else if(p[2].revents&POLLIN){int k=sidepressed(side);if(k<0){close(side);side=-1;}else if(k&&closed)show_until=monotime()+5;}
 }

 if(d.fd>=0&&power(&d,0)){perror("shutdown blank");rc=1;}release(&d);if(lid>=0)close(lid);if(side>=0)close(side);if(ue>=0)close(ue);close(lock);return rc;
}
