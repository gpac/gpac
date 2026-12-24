#include "tests.h"

#if !defined(GPAC_DISABLE_PIN) && !defined(GPAC_DISABLE_DOC)

#include "../in_pipe.c"

//an unescaped \0 in the help string cuts everything after it
unittest(pin_help_is_complete)
{
	const char *help = PipeInRegister.help;
	assert_not_null(help);
	assert_not_null(strstr(help, "with `\\0` or `\\n` terminator"));
	assert_not_null(strstr(help, "`GPACPIF`"));
	assert_not_null(strstr(help, "`GPACPIR`"));
	assert_not_null(strstr(help, "`GPACPIC`"));
	//last line
	assert_not_null(strstr(help, "blocking mode or non-blocking mode.\n"));
}

#else
unittest_disabled(pin_help_is_complete, "pipe input or filter help disabled")
#endif
