#pragma once
// The obsMix Controller has no libobs: the log calls of the code it shares with obsMix (SrtLink, NdiLoad)
// go to Qt's debug output.
#include <cstdarg>
#include <cstdio>

#include <QtGlobal>

enum { LOG_ERROR = 100, LOG_WARNING = 200, LOG_INFO = 300, LOG_DEBUG = 400 };

inline void blog(int level, const char *format, ...)
{
	char text[1024];
	va_list args;
	va_start(args, format);
	vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	if (level <= LOG_WARNING)
		qWarning("%s", text);
	else
		qInfo("%s", text);
}
