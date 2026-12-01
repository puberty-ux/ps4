#include <proto-include.h>
#include <SDL2/SDL.h>
#include <stdlib.h>
#include <string.h>

#include "types.h"
#include "ttf_render.h"
#include "menu.h"

/******************************************************************************************************************************************************/
/* TTF functions to load and convert fonts                                                                                                             */
/******************************************************************************************************************************************************/

static int ttf_inited = 0;

static FT_Library freetype;
static FT_Face face[4];
static int f_face[4] = {0, 0, 0, 0};

int TTFLoadFont(int set, const char * path, void * from_memory, int size_from_memory)
{
   
    if(!ttf_inited)
        FT_Init_FreeType(&freetype);
    ttf_inited = 1;

    f_face[set] = 0;

    if(path) {
        if(FT_New_Face(freetype, path, 0, &face[set])<0) return -1;
    } else {
        if(FT_New_Memory_Face(freetype, from_memory, size_from_memory, 0, &face[set])) return -1;
        }

    f_face[set] = 1;

    return 0;
}

/* release all */

void TTFUnloadFont()
{
   if(!ttf_inited) return;
   FT_Done_FreeType(freetype);
   ttf_inited = 0;
}

/* function to render the character
chr : character from 0 to 255
bitmap: u8 bitmap passed to render the character character (max 256 x 256 x 1 (8 bits Alpha))
*w : w is the bitmap width as input and the width of the character (used to increase X) as output
*h : h is the bitmap height as input and the height of the character (used to Y correction combined with y_correction) as output
y_correction : the Y correction to display the character correctly in the screen

*/
/*
void TTF_to_Bitmap(uint8_t chr, uint8_t * bitmap, short *w, short *h, short *y_correction)
{
    if(f_face[0]) FT_Set_Pixel_Sizes(face[0], (*w), (*h));
    if(f_face[1]) FT_Set_Pixel_Sizes(face[1], (*w), (*h));
    if(f_face[2]) FT_Set_Pixel_Sizes(face[2], (*w), (*h));
    if(f_face[3]) FT_Set_Pixel_Sizes(face[3], (*w), (*h));
    
    FT_GlyphSlot slot;

    memset(bitmap, 0, (*w) * (*h));

    FT_UInt index;

    if(f_face[0] && (index = FT_Get_Char_Index(face[0], (char) chr))!=0 
        && !FT_Load_Glyph(face[0], index, FT_LOAD_RENDER )) slot = face[0]->glyph;
    else if(f_face[1] && (index = FT_Get_Char_Index(face[1], (char) chr))!=0 
        && !FT_Load_Glyph(face[1], index, FT_LOAD_RENDER )) slot = face[1]->glyph;
    else if(f_face[2] && (index = FT_Get_Char_Index(face[2], (char) chr))!=0 
        && !FT_Load_Glyph(face[2], index, FT_LOAD_RENDER )) slot = face[2]->glyph;
    else if(f_face[3] && (index = FT_Get_Char_Index(face[3], (char) chr))!=0 
        && !FT_Load_Glyph(face[3], index, FT_LOAD_RENDER )) slot = face[3]->glyph;
    else {(*w) = 0; return;}

    int n, m, ww;

    *y_correction = (*h) - 1 - slot->bitmap_top;
    
    ww = 0;

    for(n = 0; n < slot->bitmap.rows; n++) {
        for (m = 0; m < slot->bitmap.width; m++) {

            if(m >= (*w) || n >= (*h)) continue;
            
            bitmap[m] = (u8) slot->bitmap.buffer[ww + m];
        }
    
    bitmap += *w;

    ww += slot->bitmap.width;
    }

    *w = ((slot->advance.x + 31) >> 6) + ((slot->bitmap_left < 0) ? -slot->bitmap_left : 0);
    *h = slot->bitmap.rows;
}

int Render_String_UTF8(u16 * bitmap, int w, int h, u8 *string, int sw, int sh)
{
    int posx = 0;
    int n, m, ww, ww2;
    u8 color;
    u32 ttf_char;

    if(f_face[0]) FT_Set_Pixel_Sizes(face[0], sw, sh);
    if(f_face[1]) FT_Set_Pixel_Sizes(face[1], sw, sh);
    if(f_face[2]) FT_Set_Pixel_Sizes(face[2], sw, sh);
    if(f_face[3]) FT_Set_Pixel_Sizes(face[3], sw, sh);

    //FT_Set_Pixel_Sizes(face, sw, sh);
    FT_GlyphSlot slot = NULL;

    memset(bitmap, 0, w * h * 2);

    while(*string) {

        if(*string == 32 || *string == 9) {posx += sw>>1; string++; continue;}

        if(*string & 128) {
            m = 1;

            if((*string & 0xf8)==0xf0) { // 4 bytes
                ttf_char = (u32) (*(string++) & 3);
                m = 3;
            } else if((*string & 0xE0)==0xE0) { // 3 bytes
                ttf_char = (u32) (*(string++) & 0xf);
                m = 2;
            } else if((*string & 0xE0)==0xC0) { // 2 bytes
                ttf_char = (u32) (*(string++) & 0x1f);
                m = 1;
            } else {string++;continue;} // error!

             for(n = 0; n < m; n++) {
                if(!*string) break; // error!
                    if((*string & 0xc0) != 0x80) break; // error!
                    ttf_char = (ttf_char <<6) |((u32) (*(string++) & 63));
             }
           
            if((n != m) && !*string) break;
        
        } else ttf_char = (u32) *(string++);

        if(ttf_char == 13 || ttf_char == 10) ttf_char='/';

        FT_UInt index;

        if(f_face[0] && (index = FT_Get_Char_Index(face[0], ttf_char))!=0 
            && !FT_Load_Glyph(face[0], index, FT_LOAD_RENDER )) slot = face[0]->glyph;
        else if(f_face[1] && (index = FT_Get_Char_Index(face[1], ttf_char))!=0 
            && !FT_Load_Glyph(face[1], index, FT_LOAD_RENDER )) slot = face[1]->glyph;
        else if(f_face[2] && (index = FT_Get_Char_Index(face[2], ttf_char))!=0 
            && !FT_Load_Glyph(face[2], index, FT_LOAD_RENDER )) slot = face[2]->glyph;
        else if(f_face[3] && (index = FT_Get_Char_Index(face[3], ttf_char))!=0 
            && !FT_Load_Glyph(face[3], index, FT_LOAD_RENDER )) slot = face[3]->glyph;
        else ttf_char = 0;

        if(ttf_char!=0 && slot->bitmap.buffer) {
            ww = ww2 = 0;

            int y_correction = sh - 1 - slot->bitmap_top;
            if(y_correction < 0) y_correction = 0;
            ww2 = y_correction * w;

            for(n = 0; n < slot->bitmap.rows; n++) {
                if(n + y_correction >= h) break;
                for (m = 0; m < slot->bitmap.width; m++) {

                    if(m + posx >= w) continue;
                    
                    color = (u8) slot->bitmap.buffer[ww + m];
                    
                    if(color) bitmap[posx + m + ww2] = (color<<8) | 0xfff;
                }
            
            ww2 += w;

            ww += slot->bitmap.width;
            }
            
        }

        if(slot) posx+= slot->bitmap.width;
    }
    return posx;
}
*/
// constructor dinamico de fuentes 32 x 32

/******************************************************************************************************************************************************/
/* Nova Vault crisp text                                                                                                                                */
/*                                                                                                                                                      */
/* Every glyph is rendered by FreeType at the exact pixel size it is shown at and kept in one 2048x2048 atlas texture, so text is sharp (no scaling   */
/* of 64x64 glyphs), spacing comes from the font (no fixed half-em spaces) and a whole screen of text is drawn from a single texture.                 */
/* Latin, Greek and Cyrillic use Inter; anything else (Japanese, Chinese, Korean ...) falls back to the PS4 system fonts.                             */
/* Copyright (C) 2026 puberty-ux and contributors. GPL-3.0.                                                                                             */
/******************************************************************************************************************************************************/

float Y_ttf = 0.0f;
float Z_ttf = 0.0f;

static int Win_X_ttf = 0;
static int Win_Y_ttf = 0;
static int Win_W_ttf = SCREEN_WIDTH;
static int Win_H_ttf = SCREEN_HEIGHT;
static u32 Win_flag = 0;

#define ATLAS_SZ    2048
#define GLYPH_SLOTS 4096         /* power of two */

typedef struct
{
    u32 ch;
    u16 px;
    u8  wt;
    u8  ok;                      /* 0 empty slot, 1 glyph, 2 no glyph in any font */
    s16 x, y, w, h;              /* place in the atlas */
    s16 left, top, adv;
} nv_glyph;

static FT_Face ui_face[2];
static int ui_face_ok[2] = {0, 0};
static int ui_weight = -1;       /* -1 = pick by size */

static nv_glyph* glyphs = NULL;
static int glyph_used = 0;
static SDL_Texture* atlas = NULL;
static u8* atlas_cpu = NULL;      /* alpha copy of the atlas, to build whole-line textures */
static int pen_x = 0, pen_y = 0, row_h = 0;

int TTFLoadUIFont(int weight, const char* path)
{
    if (weight < 0 || weight > 1)
        return -1;

    if (!ttf_inited)
        FT_Init_FreeType(&freetype);
    ttf_inited = 1;

    ui_face_ok[weight] = (FT_New_Face(freetype, path, 0, &ui_face[weight]) == 0);
    return ui_face_ok[weight] ? 0 : -1;
}

void ttf_set_weight(int weight)
{
    ui_weight = weight;
}

void set_ttf_window(int x, int y, int width, int height, u32 mode)
{
    Win_X_ttf = x;
    Win_Y_ttf = y;
    Win_W_ttf = width;
    Win_H_ttf = height;
    Win_flag = mode;
    Y_ttf = 0.0f;
    Z_ttf = 0.0f;
}

static void atlas_reset(void)
{
    if (glyphs)
        memset(glyphs, 0, sizeof(nv_glyph) * GLYPH_SLOTS);
    glyph_used = 0;
    pen_x = pen_y = row_h = 0;
}

u16 * init_ttf_table(u8 *texture)
{
    if (!glyphs)
        glyphs = calloc(GLYPH_SLOTS, sizeof(nv_glyph));
    atlas_reset();
    return (u16*) texture;
}

void reset_ttf_frame(void)
{
}

static int atlas_ready(void)
{
    if (atlas)
        return 1;

    atlas = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, ATLAS_SZ, ATLAS_SZ);
    if (!atlas)
        return 0;

    SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND);
    if (!atlas_cpu)
        atlas_cpu = calloc(ATLAS_SZ, ATLAS_SZ);
    if (!glyphs)
        glyphs = calloc(GLYPH_SLOTS, sizeof(nv_glyph));
    atlas_reset();
    return glyphs != NULL;
}

/* em size in pixels for Apollo's (sw, sh) box sizes */
static int em_for(int sh)
{
    int px = (sh * 3 + 2) / 4;
    return px < 8 ? 8 : (px > 160 ? 160 : px);
}

static FT_GlyphSlot render_glyph(u32 ch, int px, int wt)
{
    FT_Face faces[6];
    int n = 0;

    if (ui_face_ok[wt]) faces[n++] = ui_face[wt];
    if (ui_face_ok[!wt]) faces[n++] = ui_face[!wt];
    for (int i = 0; i < 4; i++)
        if (f_face[i]) faces[n++] = face[i];

    for (int i = 0; i < n; i++)
    {
        FT_UInt index = FT_Get_Char_Index(faces[i], ch);
        if (!index)
            continue;

        FT_Set_Pixel_Sizes(faces[i], 0, px);
        if (FT_Load_Glyph(faces[i], index, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT) == 0)
            return faces[i]->glyph;
    }
    return NULL;
}

static nv_glyph* get_glyph(u32 ch, int px, int wt)
{
    u32 h = (ch * 2654435761u) ^ ((u32) px * 40503u) ^ ((u32) wt * 0x9E3779B9u);
    nv_glyph* g;

    for (;;)
    {
        for (int probe = 0; probe < GLYPH_SLOTS; probe++)
        {
            g = &glyphs[(h + probe) & (GLYPH_SLOTS - 1)];
            if (!g->ok)
                break;
            if (g->ch == ch && g->px == px && g->wt == wt)
                return g;
        }

        if (glyph_used < GLYPH_SLOTS * 3 / 4)
            break;
        atlas_reset();             /* table too full: start over */
    }

    FT_GlyphSlot slot = render_glyph(ch, px, wt);
    g->ch = ch;
    g->px = px;
    g->wt = wt;
    g->ok = 2;
    glyph_used++;

    if (!slot)
        return g;

    int w = slot->bitmap.width, hgt = slot->bitmap.rows;
    g->left = slot->bitmap_left;
    g->top = slot->bitmap_top;
    g->adv = (slot->advance.x + 32) >> 6;
    g->w = w;
    g->h = hgt;
    g->ok = 1;

    if (w <= 0 || hgt <= 0)
        return g;

    if (pen_x + w + 1 > ATLAS_SZ)
    {
        pen_x = 0;
        pen_y += row_h + 1;
        row_h = 0;
    }
    if (pen_y + hgt + 1 > ATLAS_SZ)
    {
        /* atlas full: start over (glyphs already drawn this frame stay on screen) */
        atlas_reset();
        return get_glyph(ch, px, wt);
    }

    u32* buf = malloc((size_t) w * hgt * 4);
    if (!buf)
    {
        g->w = g->h = 0;
        return g;
    }

    for (int y = 0; y < hgt; y++)
    {
        const u8* src = slot->bitmap.buffer + y * slot->bitmap.pitch;
        for (int x = 0; x < w; x++)
            buf[y * w + x] = ((u32) src[x] << 24) | 0x00FFFFFF;
    }

    SDL_Rect r = { pen_x, pen_y, w, hgt };
    SDL_UpdateTexture(atlas, &r, buf, w * 4);
    free(buf);

    if (atlas_cpu)
        for (int y = 0; y < hgt; y++)
            memcpy(atlas_cpu + (size_t)(pen_y + y) * ATLAS_SZ + pen_x, slot->bitmap.buffer + y * slot->bitmap.pitch, w);

    g->x = pen_x;
    g->y = pen_y;
    pen_x += w + 1;
    if (hgt > row_h)
        row_h = hgt;

    return g;
}

static u32 next_utf8(const u8** p)
{
    const u8* s = *p;
    u32 c = *s++;
    int extra = 0;

    if (c >= 0xF0) { c &= 0x07; extra = 3; }
    else if (c >= 0xE0) { c &= 0x0F; extra = 2; }
    else if (c >= 0xC0) { c &= 0x1F; extra = 1; }
    else if (c >= 0x80) { *p = s; return '?'; }

    while (extra--)
    {
        if ((*s & 0xC0) != 0x80) { *p = s; return '?'; }
        c = (c << 6) | (*s++ & 0x3F);
    }

    *p = s;
    return c;
}

/* display UTF8 string at posx/posy (top of the line). With color 0 nothing is drawn and only the width is returned. */
int display_ttf_string(int posx, int posy, const char *string, u32 color, u32 bkcolor, int sw, int sh, int (*DrawIcon_cb)(int, int, char))
{
    const u8* s = (const u8*) string;
    int lenx = 0;
    int px = em_for(sh);
    int wt = (ui_weight >= 0) ? ui_weight : (px >= 40);
    int base = (sh * 78) / 100;      /* baseline inside the line box */
    int draw = (color != 0) && atlas_ready();

    (void) sw;

    if (!glyphs && !atlas_ready())
        return 0;

    if (draw)
    {
        SDL_SetTextureColorMod(atlas, RGBA_R(color), RGBA_G(color), RGBA_B(color));
        SDL_SetTextureAlphaMod(atlas, RGBA_A(color));
    }

    while (*s)
    {
        if (posy >= Win_H_ttf)
            break;

        u32 ch = next_utf8(&s);

        if (Win_flag & WIN_SKIP_LF)
        {
            if (ch == '\r' || ch == '\n') ch = ' ';
        }
        else if (Win_flag & WIN_DOUBLE_LF)
        {
            if (ch == '\r') { if (posx > lenx) lenx = posx; posx = 0; continue; }
            if (ch == '\n') { posy += sh; continue; }
        }
        else if (ch == '\n')
        {
            if (posx > lenx) lenx = posx;
            posx = 0;
            posy += sh;
            continue;
        }

        if (ch < 32)
        {
            int resx = DrawIcon_cb ? DrawIcon_cb(posx, posy, (char) ch) : 0;
            if (resx > 0)
            {
                posx += resx;
                if (draw)
                {
                    /* icons may change texture state */
                    SDL_SetTextureColorMod(atlas, RGBA_R(color), RGBA_G(color), RGBA_B(color));
                    SDL_SetTextureAlphaMod(atlas, RGBA_A(color));
                }
                continue;
            }
            ch = ' ';
        }

        nv_glyph* g = get_glyph(ch, px, wt);
        if (g->ok != 1)
            g = get_glyph('?', px, wt);
        if (g->ok != 1)
            continue;

        if ((Win_flag & WIN_AUTO_LF) && posx + g->adv > Win_W_ttf)
        {
            posx = 0;
            posy += sh;
        }

        if (draw && g->w > 0 && posx + g->adv <= Win_W_ttf && posy + sh <= Win_H_ttf)
        {
            if (bkcolor)
            {
                SDL_Rect bk = { Win_X_ttf + posx, Win_Y_ttf + posy, g->adv, sh };
                SDL_SetRenderDrawColor(renderer, RGBA_R(bkcolor), RGBA_G(bkcolor), RGBA_B(bkcolor), RGBA_A(bkcolor));
                SDL_RenderFillRect(renderer, &bk);
            }

            SDL_Rect src = { g->x, g->y, g->w, g->h };
            SDL_Rect dst = { Win_X_ttf + posx + g->left, Win_Y_ttf + posy + base - g->top, g->w, g->h };
            SDL_RenderCopy(renderer, atlas, &src, &dst);
        }

        posx += g->adv;
    }

    Y_ttf = (float) posy + sh;

    if (posx < lenx) posx = lenx;
    return posx;
}

int width_ttf_string(const char *string, int sw, int sh)
{
    return display_ttf_string(0, 0, string, 0, 0, sw, sh, NULL);
}


/******************************************************************************************************************************************************/
/* Whole-line text cache: each line of text is drawn once into its own texture and then shown with a single draw call per frame (instead of one     */
/* draw per letter). This is what keeps lists smooth on the PS4.                                                                                      */
/******************************************************************************************************************************************************/

#define LINE_SLOTS 1024
#define LINE_MAX_W 4096

typedef struct
{
    u32 hash;
    u16 sh;
    u8  wt;
    u8  used;
    char* str;
    SDL_Texture* tex;
    int w, h, width, minx;
    u32 last;
} line_t;

static line_t* lines = NULL;
static int line_count = 0;
static u32 line_frame = 0;

void ttf_line_frame(void)
{
    line_frame++;

    /* drop lines nobody drew for ~4 seconds once the cache gets big */
    if (lines && line_count > LINE_SLOTS / 2 && (line_frame % 30) == 0)
    {
        for (int i = 0; i < LINE_SLOTS; i++)
            if (lines[i].used && line_frame - lines[i].last > 240)
            {
                if (lines[i].tex) SDL_DestroyTexture(lines[i].tex);
                free(lines[i].str);
                lines[i].used = 2;       /* tombstone keeps probing chains intact */
                lines[i].tex = NULL;
                lines[i].str = NULL;
                line_count--;
            }
    }
}

static u32 _hash(const char* s, int sh, int wt)
{
    u32 h = 2166136261u ^ (u32) sh * 16777619u ^ (u32) wt;
    for (; *s; s++)
        h = (h ^ (u8) *s) * 16777619u;
    return h;
}

/* lays the string out; returns width, fills glyph list when given */
static int _layout(const char* string, int px, int wt, int* minx, int* maxx)
{
    const u8* s = (const u8*) string;
    int x = 0;
    *minx = 0;
    *maxx = 0;

    while (*s)
    {
        u32 ch = next_utf8(&s);
        if (ch == '\n' || ch == '\r' || ch < 32) ch = ' ';
        nv_glyph* g = get_glyph(ch, px, wt);
        if (g->ok != 1) g = get_glyph('?', px, wt);
        if (g->ok != 1) continue;
        if (x + g->left < *minx) *minx = x + g->left;
        if (x + g->left + g->w > *maxx) *maxx = x + g->left + g->w;
        x += g->adv;
    }
    if (x > *maxx) *maxx = x;
    return x;
}

static line_t* _line_get(const char* string, int sh, int wt)
{
    u32 h = _hash(string, sh, wt);
    line_t* free_slot = NULL;

    if (!lines)
    {
        lines = calloc(LINE_SLOTS, sizeof(line_t));
        if (!lines) return NULL;
    }

    for (int probe = 0; probe < LINE_SLOTS; probe++)
    {
        line_t* l = &lines[(h + probe) & (LINE_SLOTS - 1)];
        if (l->used == 1)
        {
            if (l->hash == h && l->sh == sh && l->wt == wt && strcmp(l->str, string) == 0)
            {
                l->last = line_frame;
                return l;
            }
            continue;
        }
        if (!free_slot) free_slot = l;
        if (l->used == 0) break;
    }

    if (!free_slot || line_count >= LINE_SLOTS * 3 / 4)
    {
        /* full: clear everything and start again */
        for (int i = 0; i < LINE_SLOTS; i++)
        {
            if (lines[i].tex) SDL_DestroyTexture(lines[i].tex);
            free(lines[i].str);
        }
        memset(lines, 0, sizeof(line_t) * LINE_SLOTS);
        line_count = 0;
        free_slot = &lines[h & (LINE_SLOTS - 1)];
    }

    if (!atlas_ready() || !atlas_cpu)
        return NULL;

    int px = em_for(sh), minx, maxx;
    int base = (sh * 78) / 100;
    int width = _layout(string, px, wt, &minx, &maxx);
    int w = maxx - minx + 2, hgt = sh + 6;
    if (w > LINE_MAX_W) w = LINE_MAX_W;
    if (w < 1) w = 1;

    u32* buf = calloc((size_t) w * hgt, 4);
    if (!buf) return NULL;

    /* compose from the atlas copy (glyphs were rendered by _layout) */
    const u8* s = (const u8*) string;
    int x = -minx;
    while (*s)
    {
        u32 ch = next_utf8(&s);
        if (ch == '\n' || ch == '\r' || ch < 32) ch = ' ';
        nv_glyph* g = get_glyph(ch, px, wt);
        if (g->ok != 1) g = get_glyph('?', px, wt);
        if (g->ok != 1) continue;

        for (int gy = 0; gy < g->h; gy++)
        {
            int ty = base - g->top + gy;
            if (ty < 0 || ty >= hgt) continue;
            const u8* src = atlas_cpu + (size_t)(g->y + gy) * ATLAS_SZ + g->x;
            u32* dst = buf + (size_t) ty * w;
            for (int gx = 0; gx < g->w; gx++)
            {
                int tx = x + g->left + gx;
                if (tx < 0 || tx >= w || !src[gx]) continue;
                u32 a = (dst[tx] >> 24) + src[gx];
                dst[tx] = ((a > 255 ? 255 : a) << 24) | 0x00FFFFFF;
            }
        }
        x += g->adv;
    }

    SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, hgt);
    if (!tex)
    {
        free(buf);
        return NULL;
    }
    SDL_UpdateTexture(tex, NULL, buf, w * 4);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    free(buf);

    if (free_slot->used == 2 || free_slot->used == 0)
        line_count++;
    free_slot->used = 1;
    free_slot->hash = h;
    free_slot->sh = sh;
    free_slot->wt = wt;
    free_slot->str = strdup(string);
    free_slot->tex = tex;
    free_slot->w = w;
    free_slot->h = hgt;
    free_slot->width = width;
    free_slot->last = line_frame;
    free_slot->minx = minx;     /* ink can start left of the pen */
    return free_slot;
}

static int _plain(const char* s)
{
    for (; *s; s++)
        if ((u8) *s < 32 && *s != '\n') return 0;
    return 1;
}

/* draws one line (no button icons) with one draw call; returns the end x */
int ttf_draw_line(int x, int y, const char* string, u32 color, int sh, int weight)
{
    int wt = weight >= 0 ? weight : (em_for(sh) >= 40);

    if (!string[0])
        return x;
    if (!_plain(string))
    {
        int old = ui_weight;
        ui_weight = wt;
        int r = display_ttf_string(x, y, string, color, 0, sh, sh, NULL);
        ui_weight = old;
        return r;
    }

    line_t* l = _line_get(string, sh, wt);
    if (!l)
        return x;

    if (color & 0xFF)
    {
        SDL_Rect dst = { Win_X_ttf + x + l->minx, Win_Y_ttf + y, l->w, l->h };
        SDL_SetTextureColorMod(l->tex, RGBA_R(color), RGBA_G(color), RGBA_B(color));
        SDL_SetTextureAlphaMod(l->tex, RGBA_A(color));
        SDL_RenderCopy(renderer, l->tex, NULL, &dst);
    }
    return x + l->width;
}

int ttf_line_width(const char* string, int sh, int weight)
{
    int wt = weight >= 0 ? weight : (em_for(sh) >= 40);
    int minx, maxx;

    if (!string[0])
        return 0;
    if (!glyphs && !atlas_ready())
        return 0;
    if (_plain(string) && lines)
    {
        u32 h = _hash(string, sh, wt);
        for (int probe = 0; probe < LINE_SLOTS; probe++)
        {
            line_t* l = &lines[(h + probe) & (LINE_SLOTS - 1)];
            if (l->used == 0) break;
            if (l->used == 1 && l->hash == h && l->sh == sh && l->wt == wt && strcmp(l->str, string) == 0)
                return l->width;
        }
    }
    return _layout(string, em_for(sh), wt, &minx, &maxx);
}
