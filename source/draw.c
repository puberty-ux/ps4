#include <string.h>
#include <threads.h>
#include <unistd.h>
#include <stdio.h>

#define STBI_ASSERT(x)
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

#include "types.h"
#include "libfont.h"
#include "menu.h"
#include "nova.h"

#include <dbglogger.h>
#define LOG dbglogger_log



/* Nova: loads an image into a free-standing texture (game icons cache) */
int nv_load_texture(const char* path, png_texture* out)
{
	int d;
	memset(out, 0, sizeof(*out));
	uint32_t* buf = (uint32_t*) stbi_load(path, &out->width, &out->height, &d, STBI_rgb_alpha);
	if (!buf)
		return 0;

	for (d = 0; d < out->width * out->height; d++)
		buf[d] = ES32(buf[d]);

	SDL_Surface* surface = SDL_CreateRGBSurfaceFrom(buf, out->width, out->height, 32, 4 * out->width,
		0xFF000000, 0x00FF0000, 0x0000FF00, 0x000000FF);
	out->texture = SDL_CreateTextureFromSurface(renderer, surface);
	SDL_FreeSurface(surface);
	stbi_image_free(buf);
	out->size = out->width * out->height * 4;
	return out->texture != NULL;
}

int LoadMenuTexture(const char* path, int idx)
{
	int d;

	LOG("Loading '%s'", path);
	if (menu_textures[idx].texture)
		SDL_DestroyTexture(menu_textures[idx].texture);

	menu_textures[idx].size = 0;
	menu_textures[idx].texture = NULL;
	menu_textures[idx].buffer = (uint32_t*) stbi_load(path, &menu_textures[idx].width, &menu_textures[idx].height, &d, STBI_rgb_alpha);

	if (!menu_textures[idx].buffer)
	{
		LOG("Error Loading texture (%s)!", path);
		return 0;
	}

	// GLES2 supports RGBA8888 only
	for (d = 0; d < menu_textures[idx].width * menu_textures[idx].height; d++)
		menu_textures[idx].buffer[d] = ES32(menu_textures[idx].buffer[d]);

	SDL_Surface* surface = SDL_CreateRGBSurfaceFrom(menu_textures[idx].buffer, menu_textures[idx].width, menu_textures[idx].height, 32, 4 * menu_textures[idx].width,
												0xFF000000, 0x00FF0000, 0x0000FF00, 0x000000FF);

	menu_textures[idx].texture = SDL_CreateTextureFromSurface(renderer, surface);

	SDL_FreeSurface(surface);
	stbi_image_free(menu_textures[idx].buffer);

	menu_textures[idx].size = menu_textures[idx].width * menu_textures[idx].height * 4;
	menu_textures[idx].buffer = NULL;
	return 1;
}

void LoadVmcTexture(int width, int height, uint8_t* icon)
{
	if (menu_textures[icon_png_file_index].texture)
		SDL_DestroyTexture(menu_textures[icon_png_file_index].texture);

	menu_textures[icon_png_file_index].width = width;
	menu_textures[icon_png_file_index].height = height;
	menu_textures[icon_png_file_index].size = width * height * 4;
	menu_textures[icon_png_file_index].buffer = NULL;

	SDL_Surface* surface = SDL_CreateRGBSurfaceFrom(icon, width, height, 32, 4 * width,
												0xFF000000, 0x00FF0000, 0x0000FF00, 0x000000FF);

	menu_textures[icon_png_file_index].texture = SDL_CreateTextureFromSurface(renderer, surface);

	SDL_FreeSurface(surface);
	free(icon);
}

// draw one background color in virtual 2D coordinates
void DrawBackground2D(u32 rgba)
{
	SDL_Rect rect = {0, 0, SCREEN_WIDTH, SCREEN_HEIGHT};

	SDL_SetRenderDrawColor(renderer, RGBA_R(rgba), RGBA_G(rgba), RGBA_B(rgba), RGBA_A(rgba));
	SDL_RenderFillRect(renderer, &rect);
}

/* Apollo screens that still draw their own content (about, hex editor ...)
 * get the v2 window: wallpaper, menu bar and one glass panel with a title.
 * With xOff > 0 they are a sheet sliding over the screen behind. */
void DrawHeader(int icon, int xOff, const char * hdrTitle, const char * headerSubTitle, u32 rgba, u32 bgrgba, int mode)
{
	(void) icon;
	(void) rgba;
	(void) bgrgba;

	if (xOff > 0 || mode)
	{
		int x = xOff > 0 ? xOff : NV_MAIN_X;
		nv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, 0x00000073);
		nv_shadow(x, NV_TOP, NV_MAIN_R - x, NV_BOTTOM - NV_TOP, NV_RADIUS, 1.0f);
		nv_fill_round(x, NV_TOP, NV_MAIN_R - x, NV_BOTTOM - NV_TOP, NV_RADIUS, 0x1B2036F5);
		nv_stroke_round(x, NV_TOP, NV_MAIN_R - x, NV_BOTTOM - NV_TOP, NV_RADIUS, 2, NV_GLASS_LINE);
		nv_tx_fit(x + 39, NV_TOP + 12, NV_MAIN_R - x - 78, hdrTitle, NV_PX_BODY + 2, 1, NV_TEXT);
		if (headerSubTitle)
			nv_tx_fit(x + 39, NV_TOP + 50, NV_MAIN_R - x - 78, headerSubTitle, NV_PX_TINY - 1, 0, NV_MUTED);
		return;
	}

	nv_wallpaper();
	nv_menubar(1.0f);
	nv_glass(NV_MARGIN, NV_TOP, NV_MAIN_R - NV_MARGIN, NV_BOTTOM - NV_TOP, NV_RADIUS, 1.0f);
	nv_tx_fit(NV_MARGIN + 39, NV_TOP + 6, 1100, hdrTitle, NV_PX_H3 + 2, 1, NV_TEXT);
	if (headerSubTitle)
		nv_tx_r(NV_MAIN_R - 39, NV_TOP + 18, headerSubTitle, NV_PX_SMALL, 0, NV_MUTED);
}

void DrawHeader_Ani(int icon, const char * hdrTitle, const char * headerSubTitle, u32 rgba, u32 bgrgba, int ani, int div)
{
	(void) ani;
	(void) div;
	DrawHeader(icon, 0, hdrTitle, headerSubTitle, rgba, bgrgba, 0);
}

void DrawBackgroundTexture(int x, u8 alpha)
{
	DrawTexture(&menu_textures[bgimg_jpg_index], x, 0, 0, SCREEN_WIDTH - x, SCREEN_HEIGHT, 0xFFFFFF00 | alpha);
}

void DrawTexture(png_texture* tex, int x, int y, int z, int w, int h, u32 rgba)
{
	SDL_Rect dest = {
		.x = x,
		.y = y,
		.w = w,
		.h = h,
	};

	SDL_SetTextureAlphaMod(tex->texture, RGBA_A(rgba));
	SDL_RenderCopy(renderer, tex->texture, NULL, &dest);
}

void DrawTextureCentered(png_texture* tex, int x, int y, int z, int w, int h, u32 rgba)
{
	x -= w / 2;
	y -= h / 2;

	DrawTexture(tex, x, y, z, w, h, rgba);
}

void DrawTextureCenteredX(png_texture* tex, int x, int y, int z, int w, int h, u32 rgba)
{
	x -= w / 2;

	DrawTexture(tex, x, y, z, w, h, rgba);
}

void DrawTextureCenteredY(png_texture* tex, int x, int y, int z, int w, int h, u32 rgba)
{
	y -= h / 2;

	DrawTexture(tex, x, y, z, w, h, rgba);
}

void DrawTextureRotated(png_texture* tex, int x, int y, int z, int w, int h, u32 rgba, float angle)
{
	SDL_Rect dest = {
		.x = x - (w / 2),
		.y = y - (h / 2),
		.w = w,
		.h = h,
	};

	SDL_RenderCopyEx(renderer, tex->texture, NULL, &dest, angle, NULL, SDL_FLIP_NONE);
}

/* opening and closing: the Nova Star grows in over the night-sky wallpaper */
void drawSplashLogo(int mode)
{
	uint32_t start = SDL_GetTicks();
	const float dur = 450.0f;

	for (;;)
	{
		float t = (SDL_GetTicks() - start) / dur;
		if (t > 1) t = 1;
		float k = nv_ease_out(mode > 0 ? t : 1 - t);

		SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0xFF);
		SDL_RenderClear(renderer);
		DrawTexture(&menu_textures[bgimg_jpg_index], 0, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, 0xFFFFFF00 | (u8)(k * 255));

		int s = 180 + (int)(k * 60);
		DrawTexture(&menu_textures[logo_png_index], (SCREEN_WIDTH - s) / 2, (SCREEN_HEIGHT - s) / 2 - 60, 0, s, s, 0xFFFFFF00 | (u8)(k * 255));
		nv_tx_c(SCREEN_WIDTH / 2, SCREEN_HEIGHT / 2 + 110, "Nova Vault", NV_PX_H2, 1, nv_alpha(NV_TEXT, k));

		SDL_RenderPresent(renderer);
		if (t >= 1)
			break;
	}
}

void drawEndLogo(void)
{
	drawSplashLogo(-1);
}

void Draw_MainMenu_Ani(void)
{
	nv_screen_enter();
}

void Draw_MainMenu(void)
{
	nv_home_draw();
}
