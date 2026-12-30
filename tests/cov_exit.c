/* See LICENSE file for copyright and license details. */
/*
 * Linked to the st binary for "make coverage" only (-Wl,--wrap). st
 * leaves through _exit when its program ends, which would lose what
 * gcov counted; and the death of the program must not interrupt the
 * writing of the counts on a regular exit.
 */
#include <signal.h>
#include <stddef.h>

void __gcov_dump(void);
void __real__exit(int);
void __real_exit(int);

void
__wrap__exit(int status)
{
	__gcov_dump();
	__real__exit(status);
}

void
__wrap_exit(int status)
{
	sigset_t set;

	sigemptyset(&set);
	sigaddset(&set, SIGCHLD);
	sigprocmask(SIG_BLOCK, &set, NULL);
	__real_exit(status);
}
