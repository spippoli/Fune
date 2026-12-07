/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "kreisel.h"
#include "kreisel_plugin.h"
#include "kreisel_plugin_load.h"
#include "kreisel_audio.h"
#include "kreisel_song.h"
#include "kreisel_save.h"
#include "kreisel_store_file.h"
#include <sys/stat.h>
#include "draw.h"
#include "gfx.h"
#include "blit.h"
#include "panel.h"
#include "input.h"

/* Render callback: only KAudio is accessed on the SDL audio thread. */
static void audio_callback(void *userdata, Uint8 *bytes, int length)
{
    k_audio_render((KAudio *)userdata, (float *)bytes, (size_t)length / (sizeof(float) * 2u));
}

static void process_event(KApp *app,SDL_Event *e,SDL_Renderer *r,int *running){
    if(e->type==SDL_KEYDOWN&&!e->key.repeat&&e->key.keysym.sym==SDLK_F9){k_dispatch(app,(KAction){K_ACT_SAVE,0,0,SDL_GetTicks()});return;}   /* F9: SAVE (the song slots, the presets: ~/.kreisel) */
    sdl_process_event(app,e,r,running);
}

static void usage(void){
    int i;
    fprintf(stderr,"usage: kreisel [--profile NAME] [--theme dark] [--page N] [--font bitmap|vector] [--panel fm1] [--menu] [--touch K] [--free] [--shot FILE.bmp]\nprofiles:");
    for(i=0;i<k_profile_count();i++){int w,h;k_profile_size(k_profile_at(i),&w,&h);fprintf(stderr," %s(%dx%d)",k_profile_at(i)->name,w,h);}
    fputc('\n',stderr);
}

int main(int argc,char **argv){
    const KProfile *profile=k_profile_default();
    const char *shot=NULL,*shot_all=NULL,*panel_name=NULL;int page=0,i,menu=0,touch=-1,free_input=0,font=-1;KThemeId theme=K_THEME_DARK;
    for(i=1;i<argc;i++){
        if(!strcmp(argv[i],"--profile")&&i+1<argc){
            profile=k_profile_find(argv[++i]);
            if(!profile){usage();return 2;}
        }else if(!strcmp(argv[i],"--page")&&i+1<argc)page=atoi(argv[++i]);
        else if(!strcmp(argv[i],"--menu"))menu=1;
        else if(!strcmp(argv[i],"--free"))free_input=1;   /* every input, whatever the device has (for testing) */
        else if(!strcmp(argv[i],"--touch")&&i+1<argc)touch=atoi(argv[++i]);
        else if(!strcmp(argv[i],"--panel")&&i+1<argc)panel_name=argv[++i];
        else if(!strcmp(argv[i],"--shot-all")&&i+1<argc)shot_all=argv[++i];
        else if(!strcmp(argv[i],"--font")&&i+1<argc){
            ++i;
            if(!strcmp(argv[i],"vector"))font=1;
            else if(!strcmp(argv[i],"bitmap"))font=0;
            else {usage();return 2;}
        }
        else if(!strcmp(argv[i],"--theme")&&i+1<argc){
            ++i;
            if(!strcmp(argv[i],"dark"))theme=K_THEME_DARK;
            else {usage();return 2;}
        }else if(!strcmp(argv[i],"--shot")&&i+1<argc)shot=argv[++i];
        else {usage();return 2;}
    }
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS,"0");
    if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER|SDL_INIT_TIMER)!=0){
        fprintf(stderr,"SDL initialization: %s\n",SDL_GetError());return 1;
    }
    int pw,ph;k_profile_size(profile,&pw,&ph);   /* the UI's size, in dp */
    int lw=pw+(panel_name?8+340:0),lh=ph>240?ph:240,scale=profile->px_w?1:panel_name?2:3;   /* a real screen: one window pixel a dp */
    if(!panel_name)lh=ph;
    SDL_Window*window=SDL_CreateWindow("Kreisel / interaction prototype",SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,lw*scale,lh*scale,SDL_WINDOW_RESIZABLE);
    if(!window){fprintf(stderr,"window: %s\n",SDL_GetError());SDL_Quit();return 1;}
    SDL_Renderer*renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
    if(!renderer)renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE);
    if(!renderer){fprintf(stderr,"renderer: %s\n",SDL_GetError());SDL_DestroyWindow(window);SDL_Quit();return 1;}
    SDL_RenderSetLogicalSize(renderer,lw,lh);
    SDL_RenderSetIntegerScale(renderer,SDL_TRUE);
    if(!ui_draw_init(profile,theme)||!sdl_blit_init(renderer,pw,ph)){fprintf(stderr,"draw init failed\n");return 1;}
    if(font>=0)g_font_vector(font);   /* --font: over the profile's */
    if(panel_name&&!panel_init(renderer,panel_name,pw+8)){fprintf(stderr,"unknown panel: %s\n",panel_name);return 2;}
    SDL_GameController*controller=NULL;
    for(i=0;i<SDL_NumJoysticks();i++)if(SDL_IsGameController(i)){
        controller=SDL_GameControllerOpen(i);if(controller)break;
    }
    KApp app;KCursorVisual cursor={0};int running=1;
    k_init(&app);k_set_shown(&app,profile->shown);k_set_layout(&app,k_profile_layout(profile));
    {static const KDeviceCaps caps={44100u,1u<<20,2000u,K_AUDIO_VOICES,K_NEED_FLOAT};k_plugin_set_caps(&caps);}   /* a desktop: room for any plugin built at 44.1 kHz */
    {   /* outside plugins: ~/.kreisel/plugins (before the song: it may name them) */
        const char *home=getenv("HOME");char dir[1024];
        if(home&&snprintf(dir,sizeof dir,"%s/.kreisel/plugins",home)<(int)sizeof dir){int n=k_plugin_load_dir(dir);if(n)fprintf(stderr,"plugins: %d loaded from %s\n",n,dir);}
    }
    if(!(shot||shot_all)){   /* SAVE's slots: ~/.kreisel/songs, presets; the song written last comes back (screenshots stay deterministic) */
        const char *home=getenv("HOME");char dir[1024];
        if(home&&snprintf(dir,sizeof dir,"%s/.kreisel",home)<(int)sizeof dir&&k_store_set(k_store_file(dir))==0&&(k_settings_load(&app),!app.set_v[K_SET_RESTORE])&&k_save_boot(&app)==0)fprintf(stderr,"song: slot %d loaded\n",app.song_from);
    }
    sdl_input_set(free_input?~0u:profile->input|(panel_name?K_IN_KNOBS|K_IN_KEYS:0));   /* a device is given the controls it has */
    if(page>0&&page<K_PAGE_COUNT)k_open_page(&app,(KPage)page);
    if(menu)k_dispatch(&app,(KAction){K_ACT_PAGE_MENU,0,0,0});
    if(touch>=0)k_dispatch(&app,(KAction){K_ACT_PARAM_DELTA,touch,0,SDL_GetTicks()});   /* turn knob K by nothing: its card opens */
    if(shot||shot_all){
        uint32_t t0=SDL_GetTicks();
        for(i=0;i<3;i++){   /* the first frame places the focus rectangles; the others let a card open (200 ms apart) */
            SDL_SetRenderDrawColor(renderer,8,8,8,255);SDL_RenderClear(renderer);
            ui_draw(&app,&cursor,t0+(uint32_t)i*200);sdl_blit(renderer,ui_draw_canvas());
            if(panel_origin()>=0)panel_draw(renderer,&app);
        }
        i=0;
        if(shot)i|=sdl_blit_save(shot,ui_draw_canvas());
        if(shot_all){
            int ow,oh;SDL_GetRendererOutputSize(renderer,&ow,&oh);
            SDL_Surface*s=SDL_CreateRGBSurfaceWithFormat(0,ow,oh,32,SDL_PIXELFORMAT_ARGB8888);
            if(!s||SDL_RenderReadPixels(renderer,NULL,SDL_PIXELFORMAT_ARGB8888,s->pixels,s->pitch)!=0||SDL_SaveBMP(s,shot_all)!=0)i|=1;
            if(s)SDL_FreeSurface(s);
        }
        panel_shutdown();sdl_blit_shutdown();ui_draw_shutdown();SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();
        return i==0?0:1;
    }
    /* Audio is optional, and screenshot mode above stays deterministic. */
    KAudio audio;
    SDL_AudioDeviceID audio_dev=0;
    if(SDL_InitSubSystem(SDL_INIT_AUDIO)==0){
        SDL_AudioSpec want={0},have={0};
        want.freq=48000;
        want.format=AUDIO_F32SYS;
        want.channels=2;
        want.samples=512;
        want.callback=audio_callback;
        want.userdata=&audio;
        audio_dev=SDL_OpenAudioDevice(NULL,0,&want,&have,SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
        if(audio_dev){
            k_audio_init(&audio,(uint32_t)have.freq);
            k_audio_sync(&audio,&app);
            SDL_PauseAudioDevice(audio_dev,0);
        }else fprintf(stderr,"audio unavailable (silent UI): %s\n",SDL_GetError());
    }else fprintf(stderr,"audio subsystem unavailable (silent UI): %s\n",SDL_GetError());
    int busy=1;
    while(running){
        SDL_Event e;
        if(busy){while(SDL_PollEvent(&e))process_event(&app,&e,renderer,&running);}
        else if(SDL_WaitEventTimeout(&e,100)){   /* still: sleep until input (or a tenth of a second) */
            process_event(&app,&e,renderer,&running);
            while(SDL_PollEvent(&e))process_event(&app,&e,renderer,&running);
        }
        k_tick(&app,SDL_GetTicks());
        if(audio_dev){
            int playhead;
            KNoteEv ne;
            SDL_LockAudioDevice(audio_dev);
            k_audio_sync(&audio,&app);
            while(k_take_note(&app,&ne))k_audio_note(&audio,ne.track,ne.note,ne.vel,ne.vel>0);
            playhead=audio.current_step;
            SDL_UnlockAudioDevice(audio_dev);
            /* Use the sample clock as the playhead when audio output is running.
             * Other platforms keep the k_tick visual clock. */
            if(app.playing && playhead>=0){
                app.step=playhead;
                app.beat=(playhead / 4) & 3;
            }
        }
        SDL_SetRenderDrawColor(renderer,8,8,8,255);SDL_RenderClear(renderer);
        busy=ui_draw(&app,&cursor,SDL_GetTicks());sdl_blit(renderer,ui_draw_canvas());
        if(panel_origin()>=0)panel_draw(renderer,&app);
        SDL_RenderPresent(renderer);
        if(busy)SDL_Delay(1);
    }
    if(controller)SDL_GameControllerClose(controller);
    if(audio_dev)SDL_CloseAudioDevice(audio_dev);
    panel_shutdown();sdl_blit_shutdown();ui_draw_shutdown();
    SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();return 0;
}
