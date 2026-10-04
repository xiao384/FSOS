"""Compile the real native icon renderer and export a labeled design catalog.

Only the surrounding catalog labels/layout use Pillow. Every icon pixel comes
from first/user/icon.c, rendered through a small host RGB framebuffer adapter.
"""
import argparse
import pathlib
import shutil
import subprocess
import tempfile

from PIL import Image, ImageDraw, ImageFont


ROOT = pathlib.Path(__file__).resolve().parents[1]
NAMES = [
    "Terminal (legacy)", "People", "Computer", "Activity", "Terminal",
    "Software", "Code", "Java", "Power", "Developer Studio", "Files",
    "Disk", "Trash", "Clock", "Settings", "About", "FSOS Launcher",
    "Document", "Python", "Editor", "Search", "Lock",
]
SIZES = (20, 32, 48, 64)
BACKGROUNDS = ((20, 29, 44), (243, 246, 250))

ADAPTER = r'''
#include <stdio.h>
#include <stdint.h>
#include "gfx.h"
#include "icon.h"

static unsigned char pixels[64][64][3];
static int size;
int gfx_is_lfb(void){return 1;}
int gfx_clip_active(void){return 0;}
int gfx_clip_intersects(int l,int t,int r,int b){
    return r>=0&&b>=0&&l<size&&t<size;
}
void gfx_alpha_over_rgb(int x,int y,uint8_t r,uint8_t g,uint8_t b,int a){
    if(x<0||x>=size||y<0||y>=size)return;
    if(a<0)a=0;if(a>256)a=256;
    unsigned char rgb[3]={r,g,b};
    for(int c=0;c<3;c++)pixels[y][x][c]=
        (unsigned char)((rgb[c]*a+pixels[y][x][c]*(256-a))/256);
}
void gfx_idx_rgb(uint8_t idx,uint8_t*r,uint8_t*g,uint8_t*b){
    static const uint32_t palette[16]={
        0x000000,0x0000AA,0x00AA00,0x00AAAA,0xAA0000,0xAA00AA,
        0xAA5500,0xAAAAAA,0x555555,0x5555FF,0x55FF55,0x55FFFF,
        0xFF5555,0xFF55FF,0xFFFF55,0xFFFFFF
    };
    uint32_t color=palette[idx&15];*r=color>>16;*g=color>>8;*b=color;
}
void gfx_pixel_idx(int x,int y,uint8_t idx){
    uint8_t r,g,b;gfx_idx_rgb(idx,&r,&g,&b);gfx_alpha_over_rgb(x,y,r,g,b,256);
}
void vga_pixel(int x,int y,uint8_t idx){gfx_pixel_idx(x,y,idx);}
int fs_read(const char*name,char*buf,int capacity){
    (void)name;(void)buf;(void)capacity;return -1;
}
int main(void){
    const int sizes[]={20,32,48,64};
    const unsigned char background[2][3]={{20,29,44},{243,246,250}};
    for(int kind=0;kind<ICON_KIND_MAX;kind++)for(int bg=0;bg<2;bg++)
    for(int s=0;s<4;s++){
        size=sizes[s];
        for(int y=0;y<size;y++)for(int x=0;x<size;x++)for(int c=0;c<3;c++)
            pixels[y][x][c]=background[bg][c];
        icon_render_big(kind,0,0,size);
        char name[64];snprintf(name,sizeof(name),"icon-%02d-%d-%d.ppm",kind,bg,size);
        FILE*f=fopen(name,"wb");if(!f)return 2;
        fprintf(f,"P6\n%d %d\n255\n",size,size);
        for(int y=0;y<size;y++)if(fwrite(pixels[y],3,(size_t)size,f)!=(size_t)size){fclose(f);return 3;}
        if(fclose(f))return 4;
    }
    return 0;
}
'''


def font(size, bold=False):
    for candidate in (
        "C:/Windows/Fonts/seguisb.ttf" if bold else "C:/Windows/Fonts/segoeui.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf" if bold
        else "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/System/Library/Fonts/Helvetica.ttc",
    ):
        if pathlib.Path(candidate).is_file():
            return ImageFont.truetype(candidate, size)
    return ImageFont.load_default()


def preview(output):
    compiler = shutil.which("gcc") or shutil.which("clang")
    if not compiler:
        raise RuntimeError("A native C compiler (GCC or Clang) is required")
    output = pathlib.Path(output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="native-icons-", dir=output) as directory:
        temporary = pathlib.Path(directory)
        source = temporary / "render.c"
        source.write_text(ADAPTER, encoding="utf-8")
        executable = temporary / "render.exe"
        command = [compiler, "-std=c11", "-O2", "-I", str(ROOT / "user"),
                   "-I", str(ROOT), "-I", str(ROOT / "kernel/drivers"),
                   "-I", str(ROOT / "kernel/core"), str(source),
                   str(ROOT / "user/icon.c"), "-o", str(executable)]
        result = subprocess.run(command, capture_output=True, text=True, errors="replace")
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        subprocess.run([str(executable)], cwd=temporary, check=True, timeout=30)

        # Kind zero shares the terminal artwork and is exported separately below.
        kinds = list(range(1, len(NAMES)))
        width, card_w, card_h, gap, margin = 1544, 496, 206, 12, 16
        height = 96 + 7 * (card_h + gap) + 28
        catalog = Image.new("RGB", (width, height), (11, 17, 28))
        draw = ImageDraw.Draw(catalog)
        title_font, label_font, small_font = font(28, True), font(17, True), font(12)
        draw.text((margin, 13), "FSOS / Native app icon collection", font=title_font, fill=(242, 247, 255))
        draw.text((margin, 53), "Actual icon.c output  |  Each row: 20 / 32 / 48 / 64 px  |  Dark and light surfaces",
                  font=font(15), fill=(151, 169, 193))
        positions = (102, 196, 292, 398)
        for index, kind in enumerate(kinds):
            x = margin + index % 3 * (card_w + gap)
            y = 92 + index // 3 * (card_h + gap)
            draw.rounded_rectangle((x, y, x + card_w - 1, y + card_h - 1), radius=10, fill=(31, 42, 59))
            draw.text((x + 14, y + 8), NAMES[kind], font=label_font, fill=(237, 244, 255))
            draw.text((x + card_w - 64, y + 12), f"#{kind:02d}", font=small_font, fill=(142, 161, 188))
            for bg, color in enumerate(BACKGROUNDS):
                row_y = y + 36 + bg * 82
                draw.rectangle((x + 6, row_y, x + card_w - 7, row_y + 77), fill=color)
                fg = (154, 173, 197) if bg == 0 else (84, 103, 126)
                draw.text((x + 16, row_y + 28), "DARK" if bg == 0 else "LIGHT", font=small_font, fill=fg)
                for center, size in zip(positions, SIZES):
                    image = Image.open(temporary / f"icon-{kind:02d}-{bg}-{size}.ppm")
                    catalog.paste(image, (x + center - size // 2, row_y + (70 - size) // 2))
        catalog.save(output / "catalog.png")
        # A plain sprite export keeps all 22 identifiers, including legacy zero.
        sheet = Image.new("RGB", (len(SIZES) * 80 * 2, len(NAMES) * 80), BACKGROUNDS[0])
        for kind in range(len(NAMES)):
            for bg in range(2):
                for index, size in enumerate(SIZES):
                    tile = Image.new("RGB", (80, 80), BACKGROUNDS[bg])
                    tile.paste(Image.open(temporary / f"icon-{kind:02d}-{bg}-{size}.ppm"),
                               ((80 - size) // 2, (80 - size) // 2))
                    sheet.paste(tile, ((bg * 4 + index) * 80, kind * 80))
        sheet.save(output / "all-sizes.png")
    print(output / "catalog.png")
    print(output / "all-sizes.png")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", default=str(ROOT.parent / "build/icon-preview"))
    preview(parser.parse_args().output)
