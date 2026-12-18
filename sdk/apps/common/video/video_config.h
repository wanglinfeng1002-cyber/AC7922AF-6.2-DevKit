#ifndef __VIDEO_CONFIG_H__
#define __VIDEO_CONFIG_H__

#ifdef __cplusplus
extern C {
#endif

#ifdef VIDEO_SUPPORT_MS_EXTENSIONS
#pragma bss_seg(".video.data.bss")
#pragma data_seg(".video.data")
#pragma const_seg(".video.text.const")
#pragma code_seg(".video.text")
#endif

#ifdef __cplusplus
}
#endif

#endif /* __VIDEO_CONFIG_H__ */
