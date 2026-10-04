// FSOS icons: a shared native design family for desktop, Dock and launcher.
#include "icon.h"
#include "vga.h"
#include "theme.h"
#include "filesys.h"

// Preserve user-installed ICN1 artwork and its existing format.
int icon_draw(const char* name,int x,int y) {
    static char buf[FS_MAX_SIZE];
    int n=fs_read(name,buf,FS_MAX_SIZE);
    if(n<8 || buf[0]!='I'||buf[1]!='C'||buf[2]!='N'||buf[3]!='1')return 0;
    int w=(uint8_t)buf[4]|((uint8_t)buf[5]<<8),h=(uint8_t)buf[6]|((uint8_t)buf[7]<<8);
    if(w<=0||h<=0||w>64||h>64||n<8+w*h)return 0;
    for(int row=0;row<h;row++)for(int col=0;col<w;col++){
        uint8_t c=(uint8_t)buf[8+row*w+col];
        vga_pixel(x+col,y+row,c<=COL_UI_DOCK_HI_SOFT?c:COL_DGRAY);
    }
    return 1;
}

// Artwork has its own stable palette, independent of light/dark UI text colors.
static const icon_color_t g_palette[ICON_KIND_MAX]={
    {COL_DGRAY,  0x2A,0x3B,0x54}, // terminal (legacy kind 0)
    {COL_LBLUE,  0x54,0x79,0xDD}, // people
    {COL_ACCENT,0x2C,0x91,0xCB}, // computer
    {COL_LGREEN,0x17,0x9D,0x85}, // activity
    {COL_DGRAY, 0x2A,0x3B,0x54}, // terminal
    {COL_ACCENT,0x43,0x79,0xD7}, // software
    {COL_ORANGE,0xD8,0x78,0x45}, // code
    {COL_ORANGE,0xCE,0x64,0x49}, // Java
    {COL_LRED,  0xD6,0x51,0x69}, // power
    {COL_LBLUE, 0x7D,0x61,0xCE}, // development studio
    {COL_LBLUE, 0x28,0x96,0xD2}, // files
    {COL_LGRAY, 0x6C,0x83,0x9D}, // disk
    {COL_LGREEN,0x4F,0x9E,0x98}, // trash
    {COL_LBLUE, 0x5F,0x74,0xCF}, // clock
    {COL_DGRAY, 0x4A,0x60,0x7D}, // settings
    {COL_LBLUE, 0x47,0x7F,0xD8}, // about
    {COL_LBLUE, 0x65,0x64,0xD8}, // FSOS launcher
    {COL_ACCENT,0x36,0x9C,0xB3}, // document
    {COL_LBLUE, 0x38,0x7F,0xB1}, // Python
    {COL_ORANGE,0xDD,0x91,0x51}, // editor
    {COL_ACCENT,0x49,0x89,0xA9}, // search
    {COL_LBLUE, 0x72,0x71,0xB5}, // lock
};
icon_color_t icon_palette_bg(int kind){return g_palette[kind>=0&&kind<ICON_KIND_MAX?kind:16];}
const icon_template_t* icon_template_get(void){
    static const icon_template_t t={64,14,50,72};return &t;
}

// Serial desktop renderer: fixed scratch storage, no heap churn. Coordinates
// are designed on a 64-unit grid and rasterized at 2x before area sampling.
#define ART 128
#define OPAQUE(rgb) (0xFF000000u|(rgb))
static uint32_t art[ART*ART];
static int iabs(int n){return n<0?-n:n;}
static uint32_t mix(uint32_t a,uint32_t b,int amount){
    uint32_t result=0;
    for(int shift=0;shift<=16;shift+=8){
        int v=(((a>>shift)&255)*(256-amount)+((b>>shift)&255)*amount)/256;
        result|=(uint32_t)v<<shift;
    }
    return result;
}
static void dot(int x,int y,uint32_t c){if(x>=0&&x<ART&&y>=0&&y<ART)art[y*ART+x]=c;}
static void rounded(int l,int t,int r,int b,int radius,uint32_t top,uint32_t bottom){
    l*=2;t*=2;r*=2;b*=2;radius*=2;
    if(radius>(r-l)/2)radius=(r-l)/2;
    if(radius>(b-t)/2)radius=(b-t)/2;
    for(int y=t;y<b;y++){
        uint32_t c=(top&0xFF000000u)|mix(top,bottom,(y-t)*256/(b-t));
        for(int x=l;x<r;x++){
            int dx=x<l+radius?l+radius-x-1:x>=r-radius?x-(r-radius):0;
            int dy=y<t+radius?t+radius-y-1:y>=b-radius?y-(b-radius):0;
            if(dx*dx+dy*dy<=radius*radius)dot(x,y,c);
        }
    }
}
static void ifill_round(int l,int t,int r,int b,int radius,uint32_t c){rounded(l,t,r,b,radius,c,c);}
static void disc_at(int cx,int cy,int radius,uint32_t c){
    for(int y=cy-radius;y<=cy+radius;y++)for(int x=cx-radius;x<=cx+radius;x++)
        if((x-cx)*(x-cx)+(y-cy)*(y-cy)<=radius*radius)dot(x,y,c);
}
static void ifcircle(int cx,int cy,int radius,uint32_t c){disc_at(cx*2,cy*2,radius*2,c);}
static void ibresenham(int x0,int y0,int x1,int y1,int stroke,uint32_t c){
    x0*=2;y0*=2;x1*=2;y1*=2;
    int dx=iabs(x1-x0),dy=iabs(y1-y0),sx=x0<x1?1:-1,sy=y0<y1?1:-1,err=dx-dy;
    for(;;){
        disc_at(x0,y0,stroke,c);
        if(x0==x1&&y0==y1)break;
        int e=2*err;if(e>-dy){err-=dy;x0+=sx;}if(e<dx){err+=dx;y0+=sy;}
    }
}
static void ifring(int cx,int cy,int radius,int stroke,uint32_t c,int open_top){
    cx*=2;cy*=2;radius*=2;stroke*=2;
    for(int y=-radius;y<=radius;y++)for(int x=-radius;x<=radius;x++){
        int d=x*x+y*y;
        if(d<=radius*radius&&d>=(radius-stroke)*(radius-stroke)&&
           !(open_top&&y<0&&iabs(x)<radius/2))dot(cx+x,cy+y,c);
    }
}
static void irect_round(int l,int t,int r,int b,int radius,int stroke,uint32_t c){
    ibresenham(l+radius,t,r-radius,t,stroke,c);ibresenham(l+radius,b,r-radius,b,stroke,c);
    ibresenham(l,t+radius,l,b-radius,stroke,c);ibresenham(r,t+radius,r,b-radius,stroke,c);
    for(int y=-radius*2-stroke;y<=radius*2+stroke;y++)for(int x=-radius*2-stroke;x<=radius*2+stroke;x++){
        int d=x*x+y*y,outer=radius*2+stroke,inner=radius*2-stroke;
        if(d<inner*inner||d>outer*outer)continue;
        dot((x<0?l+radius:r-radius)*2+x,(y<0?t+radius:b-radius)*2+y,c);
    }
}
static void polygon(const int* p,int count,uint32_t c){
    for(int y=0;y<ART;y++){
        int cuts[12],n=0;
        for(int i=0,j=count-1;i<count;j=i++){
            int x0=p[j*2]*2,y0=p[j*2+1]*2,x1=p[i*2]*2,y1=p[i*2+1]*2;
            if((y0<=y&&y1>y)||(y1<=y&&y0>y))cuts[n++]=x0+(y-y0)*(x1-x0)/(y1-y0);
        }
        for(int i=1;i<n;i++){int v=cuts[i],j=i;while(j>0&&cuts[j-1]>v){cuts[j]=cuts[j-1];j--;}cuts[j]=v;}
        for(int i=0;i+1<n;i+=2)for(int x=cuts[i];x<=cuts[i+1];x++)dot(x,y,c);
    }
}
#define LINE(x0,y0,x1,y1,w,c) ibresenham(x0,y0,x1,y1,w,c)
#define BOX(l,t,r,b,rad,c) ifill_round(l,t,r,b,rad,c)

static void paint(int kind){
    icon_color_t pc=icon_palette_bg(kind);
    uint32_t base=((uint32_t)pc.r<<16)|((uint32_t)pc.g<<8)|pc.b;
    const uint32_t white=OPAQUE(0xF8FBFF),ink=OPAQUE(0x17324D);
    const uint32_t pale=OPAQUE(0xBDE7FF),mint=OPAQUE(0x8AF2D4),gold=OPAQUE(0xFFE19A);
    for(int i=0;i<ART*ART;i++)art[i]=0;
    BOX(2,3,62,63,14,0x2408172B);
    rounded(2,1,62,61,14,OPAQUE(mix(base,0xFFFFFF,60)),OPAQUE(mix(base,0x112B52,40)));
    switch(kind){
    case 0:case 4:
        BOX(11,15,53,49,6,OPAQUE(0x13243A));LINE(15,23,49,23,1,OPAQUE(0x3D566E));
        ifcircle(17,19,1,mint);ifcircle(22,19,1,pale);
        LINE(20,29,27,35,3,white);LINE(27,35,20,41,3,white);LINE(34,41,44,41,3,mint);break;
    case 1:
        ifcircle(42,28,6,pale);BOX(32,36,53,49,9,pale);
        ifcircle(27,23,8,white);BOX(13,35,42,51,12,white);break;
    case 2:
        BOX(10,14,54,44,5,white);rounded(14,18,50,39,2,OPAQUE(0x215E92),OPAQUE(0x37BAC5));
        LINE(18,34,29,24,2,pale);LINE(29,24,41,31,2,pale);
        LINE(32,44,32,50,3,white);LINE(23,51,41,51,3,white);break;
    case 3:
        BOX(10,15,54,49,6,OPAQUE(0x105E59));
        LINE(16,26,48,26,1,OPAQUE(0x28847B));LINE(16,39,48,39,1,OPAQUE(0x28847B));
        LINE(16,34,23,34,3,white);LINE(23,34,28,24,3,white);
        LINE(28,24,34,42,3,mint);LINE(34,42,40,30,3,mint);LINE(40,30,48,30,3,mint);break;
    case 5:
        ifring(32,24,10,3,white,0);BOX(16,25,48,51,5,white);
        BOX(24,32,30,38,1,OPAQUE(0x4D8FDA));BOX(34,32,40,38,1,OPAQUE(0x4D8FDA));
        BOX(24,42,30,48,1,OPAQUE(0x4D8FDA));BOX(34,42,40,48,1,OPAQUE(0x6CBECD));break;
    case 6:
        LINE(25,22,16,32,3,white);LINE(16,32,25,42,3,white);
        LINE(39,22,48,32,3,white);LINE(48,32,39,42,3,white);LINE(35,19,29,45,3,gold);break;
    case 7:
        irect_round(38,28,52,42,5,3,white);BOX(16,27,44,48,7,white);
        LINE(18,52,45,52,2,gold);LINE(24,21,27,16,2,gold);LINE(35,21,38,15,2,gold);break;
    case 8:
        ifring(32,35,18,4,white,1);LINE(32,15,32,33,4,white);break;
    case 9:
        BOX(10,15,54,49,6,OPAQUE(0x393264));BOX(13,19,24,45,2,OPAQUE(0x665991));
        LINE(29,25,34,30,2,white);LINE(34,30,29,35,2,white);LINE(39,35,46,35,2,mint);
        LINE(28,42,44,42,1,pale);ifcircle(17,23,1,gold);ifcircle(17,29,1,pale);break;
    case 10:
        BOX(10,17,31,30,4,OPAQUE(0xB5E4FF));BOX(10,22,54,49,5,OPAQUE(0x84CFFF));
        BOX(20,20,46,39,3,white);rounded(9,28,55,51,5,OPAQUE(0xE0F5FF),OPAQUE(0xACDCFA));
        LINE(18,46,44,46,1,OPAQUE(0x79BADD));break;
    case 11:
        rounded(13,16,51,49,6,white,OPAQUE(0xCFDAE7));BOX(18,22,46,34,2,OPAQUE(0x375470));
        LINE(21,27,43,27,1,pale);LINE(20,41,31,41,2,OPAQUE(0x7995B2));ifcircle(42,41,2,OPAQUE(0x2BB597));break;
    case 12:
        BOX(21,26,44,52,4,white);LINE(18,22,47,22,3,white);LINE(27,16,37,16,3,white);
        LINE(28,32,28,45,2,OPAQUE(0x6FABA9));LINE(37,32,37,45,2,OPAQUE(0x6FABA9));break;
    case 13:
        ifcircle(32,32,22,white);
        LINE(32,14,32,17,1,OPAQUE(0x95A8C8));LINE(47,32,50,32,1,OPAQUE(0x95A8C8));
        LINE(32,47,32,50,1,OPAQUE(0x95A8C8));LINE(14,32,17,32,1,OPAQUE(0x95A8C8));
        LINE(32,21,32,32,3,ink);LINE(32,32,42,37,3,ink);ifcircle(32,32,2,OPAQUE(0xE8796A));break;
    case 14:
        LINE(17,17,17,47,3,white);LINE(32,17,32,47,3,white);LINE(47,17,47,47,3,white);
        ifcircle(17,26,6,ink);ifcircle(32,40,6,ink);ifcircle(47,29,6,ink);
        ifcircle(17,25,5,mint);ifcircle(32,39,5,pale);ifcircle(47,28,5,OPAQUE(0xD0C4FF));break;
    case 15:
        ifring(32,32,22,2,OPAQUE(0x9DCAFA),0);ifcircle(32,21,3,white);
        LINE(32,30,32,46,4,white);LINE(27,46,37,46,2,white);break;
    case 16:
        BOX(16,16,24,50,2,white);BOX(21,16,48,24,2,white);BOX(21,30,41,38,2,white);
        BOX(41,42,50,51,3,mint);break;
    case 17: {
        const int page[]={18,12,36,12,47,23,47,53,18,53};polygon(page,5,white);
        const int fold[]={36,12,36,23,47,23};polygon(fold,3,pale);
        LINE(24,30,40,30,2,OPAQUE(0x6CA4BD));LINE(24,37,40,37,2,OPAQUE(0x6CA4BD));
        LINE(24,44,34,44,2,OPAQUE(0x6CA4BD));break; }
    case 18:
        BOX(19,13,44,32,6,white);BOX(13,25,34,39,5,white);
        BOX(30,25,51,39,5,gold);BOX(20,32,45,51,6,gold);
        LINE(21,27,31,27,2,OPAQUE(0x3D87B5));LINE(33,37,43,37,2,OPAQUE(0x3D87B5));
        ifcircle(26,19,2,ink);ifcircle(38,45,2,ink);break;
    case ICON_KIND_EDITOR: {
        BOX(13,12,42,53,4,white);LINE(19,22,35,22,2,OPAQUE(0xBBC9D4));
        LINE(19,30,31,30,2,OPAQUE(0xBBC9D4));LINE(19,38,26,38,2,OPAQUE(0xBBC9D4));
        const int pen[]={29,44,43,22,51,27,37,49};polygon(pen,4,OPAQUE(0x28516D));
        const int nib[]={29,44,37,49,28,53};polygon(nib,3,ink);
        const int cap[]={43,22,46,17,54,22,51,27};polygon(cap,4,pale);break; }
    case ICON_KIND_SEARCH:
        ifring(27,27,15,4,white,0);LINE(38,38,50,50,4,white);break;
    case ICON_KIND_LOCK:
        irect_round(22,15,42,37,9,4,white);BOX(16,28,48,52,5,white);
        ifcircle(32,38,3,ink);LINE(32,40,32,45,2,ink);break;
    }
}

int icon_render_big(int kind,int x,int y,int size){
    if(size<=0)return 1;
    if(gfx_clip_active()&&!gfx_clip_intersects(x,y,x+size-1,y+size-1))return 1;
    if(kind<0||kind>=ICON_KIND_MAX)kind=16;
    paint(kind);
    int lfb=gfx_is_lfb();uint8_t palette[32][3];
    if(!lfb)for(int i=0;i<32;i++)gfx_idx_rgb(i,&palette[i][0],&palette[i][1],&palette[i][2]);
    for(int py=0;py<size;py++)for(int px=0;px<size;px++){
        unsigned a=0,r=0,g=0,b=0;
        // Four area samples; premultiplied RGB preserves transparent edge color.
        for(int sy=0;sy<2;sy++)for(int sx=0;sx<2;sx++){
            int ax=(int)(((int64_t)px*4+1+sx*2)*ART/((int64_t)size*4));
            int ay=(int)(((int64_t)py*4+1+sy*2)*ART/((int64_t)size*4));
            uint32_t c=art[ay*ART+ax];unsigned alpha=c>>24;
            a+=alpha;r+=((c>>16)&255)*alpha;g+=((c>>8)&255)*alpha;b+=(c&255)*alpha;
        }
        if(!a)continue;
        r/=a;g/=a;b/=a;
        if(lfb)gfx_alpha_over_rgb(x+px,y+py,(uint8_t)r,(uint8_t)g,(uint8_t)b,(int)(a*256/(4*255)));
        else if(a>=4*128){
            int best=0,distance=0x7FFFFFFF;
            for(int i=0;i<32;i++){
                int dr=(int)r-palette[i][0],dg=(int)g-palette[i][1],db=(int)b-palette[i][2];
                int d=dr*dr+dg*dg+db*db;if(d<distance){distance=d;best=i;}
            }
            gfx_pixel_idx(x+px,y+py,(uint8_t)best);
        }
    }
    return 1;
}
int icon_draw_builtin(int id,int x,int y){
    static const int kinds[ICON_COUNT]={4,1,2,3,ICON_KIND_LOCK,5};
    return icon_render_big(id>=0&&id<ICON_COUNT?kinds[id]:16,x,y,ICON_SIZE);
}
int icon_draw_auto(const char* name,int id,int x,int y){
    if(name&&icon_draw(name,x,y))return 1;
    return icon_draw_builtin(id,x,y);
}
void icon_render(int kind,int x,int y){icon_render_big(kind,x,y,ICON_SIZE);}
icon_label_pos_t icon_label_layout(int x,int y,int size,int width){
    icon_label_pos_t pos={x+(size-width)/2,y+size+12};return pos;
}
