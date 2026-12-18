#include "aquarium_sound.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { RATE=16000, LOOP=RATE*4, HDR=44, DATA=RATE*2*60*60 };
static const unsigned durations[]={3840,1600,3840,4480,2560,3200,2240,4160,11200};
static int16_t *samples;
static int16_t *sfx_buf[AQUARIUM_SFX_COUNT];
_Static_assert(sizeof(durations)/sizeof(*durations)==AQUARIUM_SFX_COUNT,"one duration per sound");

static void add_bubble(int16_t *buf,unsigned len,unsigned start,unsigned dur,float f0,float f1,float amp,bool puffer)
{
    const float tau=6.28318530718f;
    float phase=0.0f;
    for(unsigned i=0;i<dur && start+i<len;++i) {
        float u=(float)i/dur;
        float fade=i<64 ? (float)i/64 : 1.0f;
        unsigned tail=dur-1-i;
        if(tail<64) fade*= (float)tail/64;
        float hz=f0+(f1-f0)*u;
        if(puffer) hz+=6.0f*sinf(tau*16.0f*(float)i/RATE);
        phase+=tau*hz/RATE;
        if(phase>=tau) phase-=tau;
        float signal=sinf(phase);
        if(puffer) signal+=0.25f*sinf(2.0f*phase);
        int value=buf[start+i]+(int)(amp*fade*expf(-(puffer ? 2.8f : 4.5f)*u)*signal);
        buf[start+i]=(int16_t)(value>32767 ? 32767 : value<-32768 ? -32768 : value);
    }
}

static void bubble_ms(int16_t *buf,unsigned len,unsigned start,unsigned dur,float f0,float f1,float amp,bool puffer)
{
    add_bubble(buf,len,start*(RATE/1000),dur*(RATE/1000),f0,f1,amp,puffer);
}

static void synthesize(void)
{
    unsigned total=LOOP;
    for(unsigned i=0;i<AQUARIUM_SFX_COUNT;++i) total+=durations[i];
    samples=calloc(total,sizeof(*samples));
    if(!samples) return;
    unsigned offset=LOOP;
    for(unsigned i=0;i<AQUARIUM_SFX_COUNT;++i) { sfx_buf[i]=samples+offset; offset+=durations[i]; }
    bubble_ms(samples,LOOP,450,75,360,520,2200,false);
    bubble_ms(samples,LOOP,1550,58,520,760,1800,false);
    bubble_ms(samples,LOOP,2650,68,420,610,2000,false);
    bubble_ms(samples,LOOP,3400,48,640,900,1500,false);
    int16_t *splash=sfx_buf[AQUARIUM_SFX_SPLASH], *scare=sfx_buf[AQUARIUM_SFX_SCARE];
    bubble_ms(splash,3840,0,72,420,720,9500,false);
    bubble_ms(splash,3840,58,62,580,960,8000,false);
    bubble_ms(splash,3840,115,52,760,1180,6500,false);
    bubble_ms(sfx_buf[AQUARIUM_SFX_BUBBLE],1600,0,82,520,960,10500,false);
    bubble_ms(sfx_buf[AQUARIUM_SFX_PUFFER],3840,0,240,220,520,10500,true);
    bubble_ms(scare,4480,0,52,340,560,8500,false);
    bubble_ms(scare,4480,36,56,440,720,8000,false);
    bubble_ms(scare,4480,72,54,540,860,7600,false);
    bubble_ms(scare,4480,112,52,620,940,7100,false);
    bubble_ms(scare,4480,156,65,390,640,6500,false);
    /* Dave underwater tool SFX: harpoon launch, net burst, tranquilizer biu, catch chime */
    int16_t *harpoon=sfx_buf[AQUARIUM_SFX_HARPOON];
    bubble_ms(harpoon,2560,0,28,980,320,8800,false);
    bubble_ms(harpoon,2560,22,125,680,210,7200,false);
    int16_t *net=sfx_buf[AQUARIUM_SFX_NET];
    bubble_ms(net,3200,0,70,220,440,8600,true);
    bubble_ms(net,3200,52,135,380,170,7400,false);
    int16_t *tranq=sfx_buf[AQUARIUM_SFX_TRANQ];
    bubble_ms(tranq,2240,0,46,1280,540,8200,false);
    bubble_ms(tranq,2240,56,64,740,1080,6800,false);
    /* Three overlapping, softly decaying notes. */
    int16_t *song=sfx_buf[AQUARIUM_SFX_SONG];
    bubble_ms(song,11200,0,340,523,525,6000,false);
    bubble_ms(song,11200,160,350,659,661,5600,false);
    bubble_ms(song,11200,320,380,784,786,5100,false);
    int16_t *caught=sfx_buf[AQUARIUM_SFX_CATCH];
    bubble_ms(caught,4160,0,105,587,602,8400,false);
    bubble_ms(caught,4160,92,155,880,910,9200,false);
}
static bool muted, enabled;
static uint32_t counts[AQUARIUM_SFX_COUNT];
#ifdef CONFIG_AQUARIUM
#include "lvgl.h"
#include "tone_player.h"
#include "jldemuxer.h"
#include <stdio.h>
static struct jlstream *stream;
static uint8_t header[HDR];
static unsigned pos;
static int held;
static uint32_t attempted;
/* LVGL publishes two latest requests; only the decoder owns playback cursors. */
_Static_assert(AQUARIUM_SFX_COUNT<=16,"sound request field");
static unsigned requests[2], seen[2], sequence;
static unsigned playing[2], cursor[2];
static unsigned interrupted;

static int sample_at(unsigned frame)
{
    int sum=samples[frame%LOOP];
    for (unsigned i=0;i<2;++i) {
        unsigned cmd=__atomic_load_n(&requests[i],__ATOMIC_ACQUIRE);
        if (cmd!=seen[i]) { seen[i]=cmd; playing[i]=(cmd&15u); cursor[i]=0; }
        unsigned k=playing[i];
        if (k<AQUARIUM_SFX_COUNT && cursor[i]<durations[k]) sum+=sfx_buf[k][cursor[i]++];
    }
    return LV_CLAMP(-32768,sum,32767);
}
static int wave_read(void *file,u8 *out,int len)
{
    (void)file;
    if(len<=0) return 0;
    unsigned n=LV_MIN((unsigned)len,HDR+DATA-pos);
    for(unsigned i=0;i<n;++i,++pos) {
        if(pos<HDR) out[i]=header[pos];
        else if(!((pos-HDR)&1u)) { held=sample_at((pos-HDR)/2); out[i]=(u8)held; }
        else out[i]=(u8)((uint16_t)held>>8);
    }
    return (int)n;
}
static int wave_seek(void *file,int offset,int whence)
{
    (void)file;
    int64_t next=offset;
    if(whence==SEEK_CUR) next+=pos;
    else if(whence==SEEK_END) next+=HDR+DATA;
    else if(whence!=SEEK_SET) return -1;
    if(next<0 || next>HDR+DATA) return -1;
    pos=(unsigned)next;
    if(pos>=HDR && ((pos-HDR)&1u)) held=samples[(pos-HDR)/2%LOOP];
    return 0;
}
static int wave_close(void *file) { (void)file; return 0; }
static int wave_fmt(void *file,struct stream_fmt *fmt);
static const struct stream_file_ops ops={.read=wave_read,.seek=wave_seek,.close=wave_close,.get_fmt=wave_fmt};
static int wave_fmt(void *file,struct stream_fmt *fmt)
{
    struct stream_file_info info={.file=file,.fname="tank.wav",.ops=&ops};
    return jldemuxer_get_tone_file_fmt(&info,fmt);
}
static void event(void *priv,int code)
{
    (void)priv;
    if(code==STREAM_EVENT_END || code==STREAM_EVENT_STOP || code==STREAM_EVENT_PREEMPTED || code==STREAM_EVENT_NEGOTIATE_FAILD)
        __atomic_store_n(&interrupted,1u,__ATOMIC_RELEASE);
}
static void stop(void)
{
    if(stream) { jlstream_stop(stream,30); jlstream_release(stream); stream=NULL; }
    __atomic_store_n(&interrupted,0u,__ATOMIC_RELEASE);
}
static void le32(uint8_t *out,uint32_t value)
{
    for(unsigned i=0;i<4;++i) out[i]=(uint8_t)(value>>(8*i));
}
static void start(void)
{
    static const uint8_t wav[]={ 'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,128,62,0,0,0,125,0,0,2,0,16,0,'d','a','t','a',0,0,0,0 };
    memcpy(header,wav,sizeof(header)); le32(header+4,HDR+DATA-8); le32(header+40,DATA);
    pos=0; held=0;
    for(unsigned i=0;i<2;++i) { seen[i]=__atomic_load_n(&requests[i],__ATOMIC_ACQUIRE); playing[i]=AQUARIUM_SFX_COUNT; }
    uint16_t uuid=jlstream_event_notify(STREAM_EVENT_GET_PIPELINE_UUID,(int)"tone");
    stream=jlstream_pipeline_parse(uuid,NODE_UUID_TONE);
    if(!stream) return;
    jlstream_set_callback(stream,NULL,event);
    jlstream_set_scene(stream,STREAM_SCENE_TONE);
    jlstream_set_coexist(stream,STREAM_COEXIST_AUTO);
    jlstream_node_ioctl(stream,NODE_UUID_DECODER,NODE_IOC_SET_FILE_LEN,HDR+DATA);
    jlstream_set_dec_file(stream,header,&ops);
    if(jlstream_start(stream)) stop();
    else printf("[AquariumAudio] started\n");
}
#endif

void aquarium_sound_init(bool off)
{
    aquarium_sound_shutdown();
    memset(counts,0,sizeof(counts)); muted=off; enabled=true;
    synthesize();
#ifdef CONFIG_AQUARIUM
    attempted=lv_tick_get()-1500u;
#endif
}
void aquarium_sound_shutdown(void)
{
    enabled=false;
#ifdef CONFIG_AQUARIUM
    stop();
#endif
    free(samples); samples=NULL;
    memset(sfx_buf,0,sizeof(sfx_buf));
}
void aquarium_sound_set_muted(bool off)
{
    if(muted==off) return;
    muted=off;
#ifdef CONFIG_AQUARIUM
    if(muted) { stop(); printf("[AquariumAudio] muted\n"); }
    else attempted=lv_tick_get()-1500u;
#endif
}
bool aquarium_sound_is_muted(void) { return muted; }
void aquarium_sound_play(aquarium_sfx_t sfx)
{
    if(!enabled || muted || (unsigned)sfx>=AQUARIUM_SFX_COUNT) return;
    ++counts[sfx];
#ifdef CONFIG_AQUARIUM
    if(stream) { ++sequence; __atomic_store_n(&requests[sequence&1u],(sequence<<4)|(unsigned)sfx,__ATOMIC_RELEASE); }
#endif
}
void aquarium_sound_poll(void)
{
#ifdef CONFIG_AQUARIUM
    if(!enabled || muted || !samples) return;
    if(__atomic_load_n(&interrupted,__ATOMIC_ACQUIRE)) { stop(); attempted=lv_tick_get(); }
    if(!stream && lv_tick_elaps(attempted)>=1500u) { attempted=lv_tick_get(); start(); }
#endif
}
void aquarium_sound_get_counts(uint32_t out[AQUARIUM_SFX_COUNT])
{
    if(out) memcpy(out,counts,sizeof(counts));
}

void aquarium_sound_pcm_check(int *quiet_pct,int *ambient_peak,int *sfx_peak)
{
    unsigned quiet=0;
    int peak_a=0,peak_b=0;
    if(samples) {
        for(unsigned i=0;i<LOOP;++i) {
            int a=abs(samples[i]);
            if(!a) ++quiet;
            if(a>peak_a) peak_a=a;
        }
        for(unsigned k=0;k<AQUARIUM_SFX_COUNT;++k) for(unsigned i=0;i<durations[k];++i) {
            int a=abs(sfx_buf[k][i]);
            if(a>peak_b) peak_b=a;
        }
    }
    if(quiet_pct) *quiet_pct=(int)(quiet*100u/LOOP);
    if(ambient_peak) *ambient_peak=peak_a;
    if(sfx_peak) *sfx_peak=peak_b;
}
