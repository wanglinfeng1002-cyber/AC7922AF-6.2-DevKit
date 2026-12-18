#include "app_config.h"

/*
 * 📝 兼容部分SDK源码残留的函数式日志入口。
 * 这里保持空实现，避免在系统早期初始化阶段再次触发串口/调试外设访问。
 */
void log_info(const char *format, ...)
{
}

void log_warn(const char *format, ...)
{
}

void log_error(const char *format, ...)
{
}

void log_debug(const char *format, ...)
{
}
