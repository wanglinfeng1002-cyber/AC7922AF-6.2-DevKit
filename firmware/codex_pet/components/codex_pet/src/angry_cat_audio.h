/* 16 kHz 单声道采样由 sound_bank.py 离线生成。 */
#pragma once
#include <stdint.h>
#include <string.h>
#include "generated/sound.h"
extern const unsigned char cat_sound[];
enum { SFX_KEY, SFX_PAIR, SFX_TRIO, SFX_CLICK, SFX_FLY, SFX_BURST, SFX_COUNT };
enum { SFX_RATE=16000, SFX_BLOCK=160, SFX_LEVEL=34, PACKS=8, NOTES=8, EXTRA=PACKS*NOTES };
_Static_assert(sizeof(clip_offsets)/sizeof(*clip_offsets)==EXTRA+2+5+1,"audio bank");
static unsigned sfx_pack,sfx_volume=SFX_LEVEL,sfx_muted;
static unsigned sfx_pending,sfx_next[SFX_COUNT],sfx_left[SFX_COUNT],sfx_pos[SFX_COUNT];
static int sfx_level=SFX_LEVEL,sfx_cut;

#if defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP
#include "media/audio_dac.h"
#include "device/gpio.h"
extern struct audio_dac_hdl dac_hdl;
static OS_MUTEX sfx_lock;
static OS_SEM sfx_wake;
static int sfx_ready,sfx_pid,sfx_busy;
static unsigned sfx_count[SFX_COUNT],sfx_bytes,sfx_errors;
static void audio_lock(void){if(sfx_ready)os_mutex_pend(&sfx_lock,0);}
static void audio_unlock(void){if(sfx_ready)os_mutex_post(&sfx_lock);}
#else
static void audio_lock(void){}
static void audio_unlock(void){}
#endif

static void sound_set(unsigned pack,unsigned volume,unsigned muted)
{
    if(pack>=PACKS || volume>100 || muted>1)return;
    audio_lock();
    if(pack!=sfx_pack || muted || !volume){sfx_cut=1;sfx_pending=0;}
    sfx_pack=pack;
    if(volume)sfx_volume=volume;
    sfx_muted=muted||!volume;
    sfx_level=sfx_muted?0:sfx_volume;
    audio_unlock();
}
static void sfx_play(unsigned id,unsigned clip)
{
    audio_lock();
#if defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP
    int notify=sfx_ready&&!sfx_busy&&!sfx_pending&&sfx_level;
#endif
    if(sfx_level){
        sfx_next[id]=clip;
        sfx_pending|=1u<<id;
    }
    audio_unlock();
#if defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP
    if(notify)os_sem_post(&sfx_wake);
#endif
}
static void sfx_key(unsigned id,int scan)
{
    static uint32_t seed=42,last;
    unsigned note;
    if(scan==57)note=5;
    else if(scan==28)note=6;
    else if(scan==14)note=7;
    else{
        seed=seed*1664525u+1013904223u;
        last=(last+1+(seed>>30))%5;
        note=last;
    }
    sfx_play(id,sfx_pack*NOTES+note);
}
static void sfx_burst(unsigned actor,uint32_t tick)
{
    static uint32_t previous;
    static int played;
    if(!sfx_level || (played && tick-previous<5000))return;
    previous=tick;played=1;
    sfx_play(SFX_BURST,EXTRA+2+actor);
}
static void sfx_init(void)
{
    memset(sfx_left,0,sizeof(sfx_left));
}
// 锁内仅领取新事件，播放位置和剩余长度只由音频线程维护。
static void sfx_take(unsigned events)
{
    if(sfx_cut){sfx_init();sfx_cut=0;}
    for(int j=0;j<SFX_COUNT;j++)if(events&(1u<<j)){
        unsigned clip=sfx_next[j];
        sfx_pos[j]=clip_offsets[clip];
        sfx_left[j]=clip_offsets[clip+1]-sfx_pos[j];
    }
    sfx_pending=0;
}
static void sfx_mix(int16_t *out,unsigned count,int level)
{
    const int16_t *pcm=(const int16_t *)cat_sound;
    for(unsigned i=0;i<count;i++){
        int sample=0;
        for(int j=0;j<SFX_COUNT;j++)if(sfx_left[j]){
            sample+=pcm[sfx_pos[j]++];
            sfx_left[j]--;
        }
        sample=sample*level/100;
        out[i]=sample>30000?30000:sample< -30000?-30000:sample;
    }
}

#if defined(CONFIG_ANGRY_CAT_APP) && CONFIG_ANGRY_CAT_APP
static void sfx_task(void *unused)
{
    int16_t mono[SFX_BLOCK];
    sfx_init();
    for(;;){
        os_sem_pend(&sfx_wake,0);
        os_mutex_pend(&sfx_lock,0);
        unsigned pending=sfx_pending;
        sfx_busy=!!pending;
        os_mutex_post(&sfx_lock);
        if(!pending)continue;
        audio_dac_set_sample_rate(&dac_hdl,SFX_RATE);
        audio_dac_set_bit_mode(&dac_hdl,0);
        int failed=audio_dac_start(&dac_hdl)<0;
        if(!failed){
            // WL83 的默认 PCM 通道在 channel_start 中初始化混音 FIFO。
            audio_dac_channel_start(NULL);
            audio_dac_set_analog_vol(&dac_hdl,6);
            audio_dac_set_digital_vol(&dac_hdl,16384);
            // 先预填 1 块静音 PCM 再解除功放静音，降低 Class-D 上电冲击电流。
            memset(mono,0,sizeof(mono));
            for(int off=0;off<(int)sizeof(mono);){
                int n=audio_dac_write(&dac_hdl,(uint8_t *)mono+off,sizeof(mono)-off);
                if(n<=0)break;
                off+=n;
            }
            gpio_direction_output(TCFG_AUDIO_DAC_PA_MUTE_PORT,!TCFG_AUDIO_DAC_PA_MUTE_LEVEL);
            // 连打期间复用 DAC，所有等待都在本任务。相同 10 ms 内的同类音合并。
            unsigned quiet=0,bytes=0;
            while(quiet<300&&!failed){
                os_mutex_pend(&sfx_lock,0);
                unsigned events=sfx_pending;
                sfx_take(events);
                int level=sfx_level;
                for(int i=0;i<SFX_COUNT;i++)if(events&(1u<<i))sfx_count[i]++;
                os_mutex_post(&sfx_lock);
                if(!level)break;
                quiet=events?0:quiet+1;
                sfx_mix(mono,SFX_BLOCK,level);
                uint32_t tick=timer_get_ms();
                for(int off=0;off<(int)sizeof(mono);){
                    int n=audio_dac_write(&dac_hdl,(uint8_t *)mono+off,sizeof(mono)-off);
                    if(n<0||timer_get_ms()-tick>300){failed=1;break;}
                    if(n){off+=n;bytes+=n;}
                    else os_time_dly(1);
                }
            }
            gpio_direction_output(TCFG_AUDIO_DAC_PA_MUTE_PORT,TCFG_AUDIO_DAC_PA_MUTE_LEVEL);
            audio_dac_channel_close(NULL);
            os_mutex_pend(&sfx_lock,0);
            sfx_bytes+=bytes;
            os_mutex_post(&sfx_lock);
            printf("[CatAudio] bytes=%u failed=%d\n",bytes,failed);
        }
        memset(sfx_left,0,sizeof(sfx_left));
        os_mutex_pend(&sfx_lock,0);
        sfx_busy=0;
        if(failed){sfx_errors++;sfx_pending=0;}
        int again=sfx_pending!=0;
        os_mutex_post(&sfx_lock);
        if(again)os_sem_post(&sfx_wake);
        if(failed)printf("[CatAudio] DAC error\n");
    }
}
static void sfx_start(void)
{
    sfx_ready=!os_mutex_create(&sfx_lock)&&!os_sem_create(&sfx_wake,0)&&
              !thread_fork("cat_audio",18,1536,0,&sfx_pid,sfx_task,NULL);
    printf("[CatAudio] ready=%d level=%d\n",sfx_ready,sfx_level);
}
#endif
