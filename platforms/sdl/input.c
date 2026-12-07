/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#include "input.h"
#include "draw.h"
#include "panel.h"

static void send(KApp*a,KActionType t,int x,int y,uint32_t ms){k_dispatch(a,(KAction){t,x,y,ms});}
static int key_group(SDL_Keycode key){
    switch(key){case SDLK_F1:return K_GROUP_PATTERN;case SDLK_F2:return K_GROUP_GLO;
        case SDLK_F3:return K_GROUP_SOUND;case SDLK_F4:return K_GROUP_ENV;
        case SDLK_F5:return K_GROUP_FX;case SDLK_F6:return K_GROUP_EDIT;default:return -1;}
}
static unsigned mask=~0u;
void sdl_input_set(unsigned m){mask=m;}
#define NAV (mask&(K_IN_PAD|K_IN_KEYBOARD))
#define ARROWS (mask&K_IN_PAD)   /* cursor keys stand in for a D-pad; a keyboard device without them (the Zero) uses WASD */
#define WASD ((mask&K_IN_KEYBOARD)&&!(mask&K_IN_PAD))
#define KNOBS (mask&K_IN_KNOBS)
#define TOUCH (mask&K_IN_TOUCH)
void sdl_process_event(KApp*a,const SDL_Event*e,SDL_Renderer*r,int*running){
    uint32_t ms=SDL_GetTicks();
    if(e->type==SDL_QUIT){*running=0;return;}
    if(e->type==SDL_KEYDOWN){
        SDL_Keycode key=e->key.keysym.sym;
        if(e->key.repeat)return;
        int group=key_group(key);
        if(group>=0){if(KNOBS)send(a,K_ACT_PAGE_GROUP_DOWN,group,0,ms);return;}   /* the F-keys stand in for page buttons */
        switch(key){
            /* a device with a D-pad or a keyboard moves a cursor; one with only knobs has no cursor keys: , . stand in
             * for SELECT (the track) and ; ' for ALGORITHM (the focus: the rows, the lanes, the menus) */
            case SDLK_UP:if(ARROWS)send(a,K_ACT_UP,0,0,ms);break;
            case SDLK_DOWN:if(ARROWS)send(a,K_ACT_DOWN,0,0,ms);break;
            case SDLK_LEFT:if(ARROWS)send(a,K_ACT_LEFT,0,0,ms);break;
            case SDLK_RIGHT:if(ARROWS)send(a,K_ACT_RIGHT,0,0,ms);break;
            case SDLK_w:if(WASD)send(a,K_ACT_UP,0,0,ms);break;
            case SDLK_s:if(WASD)send(a,K_ACT_DOWN,0,0,ms);break;
            case SDLK_a:if(WASD)send(a,K_ACT_LEFT,0,0,ms);break;
            case SDLK_d:if(WASD)send(a,K_ACT_RIGHT,0,0,ms);break;
            case SDLK_COMMA:if(!NAV&&KNOBS)send(a,K_ACT_SELECT_DELTA,-1,0,ms);break;   /* , . SELECT (HOME held: the track) */
            case SDLK_PERIOD:if(!NAV&&KNOBS)send(a,K_ACT_SELECT_DELTA,1,0,ms);break;
            case SDLK_SEMICOLON:if(!NAV&&KNOBS)send(a,K_ACT_TYPE_DELTA,-1,0,ms);break;   /* ; ' ALGORITHM: the engine, the effect */
            case SDLK_QUOTE:if(!NAV&&KNOBS)send(a,K_ACT_TYPE_DELTA,1,0,ms);break;
            case SDLK_RETURN:case SDLK_KP_ENTER:if(NAV)send(a,K_ACT_ACCEPT,0,0,ms);break;
            case SDLK_ESCAPE:case SDLK_HOME:send(a,K_ACT_BACK,0,0,ms);break;
            case SDLK_TAB:if(NAV)send(a,K_ACT_PAGE_MENU,0,0,ms);break;
            case SDLK_SPACE:send(a,K_ACT_PLAY,0,0,ms);break;
            case SDLK_PAGEUP:if(NAV)send(a,K_ACT_TRACK_DELTA,-1,0,ms);break;
            case SDLK_PAGEDOWN:if(NAV)send(a,K_ACT_TRACK_DELTA,1,0,ms);break;
            case SDLK_EQUALS:case SDLK_KP_PLUS:if(NAV)send(a,K_ACT_VALUE_DELTA,5,0,ms);break;
            case SDLK_MINUS:case SDLK_KP_MINUS:if(NAV)send(a,K_ACT_VALUE_DELTA,-5,0,ms);break;
            case SDLK_1:case SDLK_2:case SDLK_3:case SDLK_4:
                if(KNOBS)send(a,K_ACT_PARAM_DELTA,key-SDLK_1,(e->key.keysym.mod & KMOD_SHIFT)?-5:5,ms);break;
            default:break;
        }
    } else if(e->type==SDL_KEYUP){int group=key_group(e->key.keysym.sym);
        if(group>=0&&KNOBS)send(a,K_ACT_PAGE_GROUP_UP,group,0,ms);
    } else if(e->type==SDL_MOUSEWHEEL){
        int delta=e->wheel.y>0?-1:e->wheel.y<0?1:0;
        if(panel_origin()>=0){      /* over the panel the wheel turns the knob under the pointer */
            int mx,my;float x,y;SDL_GetMouseState(&mx,&my);SDL_RenderWindowToLogical(r,mx,my,&x,&y);
            if((int)x>=panel_origin()){
                panel_wheel(a,(int)x-panel_origin(),(int)y,e->wheel.y,(SDL_GetModState()&KMOD_SHIFT)!=0,ms);
                return;
            }
        }
        if(delta&&(NAV||KNOBS))send(a,delta>0?K_ACT_FOCUS_NEXT:K_ACT_FOCUS_PREV,0,0,ms);
    } else if(e->type==SDL_MOUSEMOTION){
        float x,y;SDL_RenderWindowToLogical(r,e->motion.x,e->motion.y,&x,&y);
        if(panel_origin()>=0)panel_hover((int)x-panel_origin(),(int)y);
        if(TOUCH&&(e->motion.state&SDL_BUTTON_LMASK))ui_touch(a,1,(int)x,(int)y,ms);   /* a drag: the value under it slides */
    } else if(e->type==SDL_MOUSEBUTTONUP && e->button.button==SDL_BUTTON_LEFT){
        float x,y;SDL_RenderWindowToLogical(r,e->button.x,e->button.y,&x,&y);
        if(panel_origin()>=0)panel_release(a,ms);
        if(TOUCH)ui_touch(a,2,(int)x,(int)y,ms);
    } else if(e->type==SDL_MOUSEBUTTONDOWN && e->button.button==SDL_BUTTON_LEFT){
        float x,y;SDL_RenderWindowToLogical(r,e->button.x,e->button.y,&x,&y);
        if(panel_origin()>=0 && (int)x>=panel_origin()){panel_press(a,(int)x-panel_origin(),(int)y,ms);return;}
        if(TOUCH)ui_touch(a,0,(int)x,(int)y,ms);   /* only a device with a touch screen has one */
    } else if(e->type==SDL_FINGERDOWN||e->type==SDL_FINGERMOTION||e->type==SDL_FINGERUP){
        int ww,wh;float x,y;SDL_GetRendererOutputSize(r,&ww,&wh);
        SDL_RenderWindowToLogical(r,(int)(e->tfinger.x*ww),(int)(e->tfinger.y*wh),&x,&y);
        if(TOUCH)ui_touch(a,e->type==SDL_FINGERDOWN?0:e->type==SDL_FINGERMOTION?1:2,(int)x,(int)y,ms);
    } else if(e->type==SDL_CONTROLLERBUTTONDOWN && (mask&K_IN_PAD)){
        switch(e->cbutton.button){
            case SDL_CONTROLLER_BUTTON_DPAD_UP:send(a,K_ACT_UP,0,0,ms);break;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN:send(a,K_ACT_DOWN,0,0,ms);break;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT:send(a,K_ACT_LEFT,0,0,ms);break;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:send(a,K_ACT_RIGHT,0,0,ms);break;
            case SDL_CONTROLLER_BUTTON_A:send(a,K_ACT_ACCEPT,0,0,ms);break;
            case SDL_CONTROLLER_BUTTON_B:send(a,K_ACT_BACK,0,0,ms);break;
            case SDL_CONTROLLER_BUTTON_START:send(a,K_ACT_PLAY,0,0,ms);break;
            case SDL_CONTROLLER_BUTTON_BACK:send(a,K_ACT_PAGE_MENU,0,0,ms);break;
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:send(a,K_ACT_TRACK_DELTA,-1,0,ms);break;
            case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:send(a,K_ACT_TRACK_DELTA,1,0,ms);break;
            default:break;
        }
    }
}
