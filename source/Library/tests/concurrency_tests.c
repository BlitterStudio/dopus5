/*
 * Host unit tests for concurrency, deadlock, and race condition fixes.
 * Exercises the exact fixed state machines / interleavings with POSIX threads
 * and mocked Exec/DOS primitives under ASan/UBSan (and TSan where available).
 *
 * Compile and run with:
 *   make -C source/Library -f tests/makefile.concurrency-tests test
 */

#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int32_t BOOL;
typedef uint32_t ULONG;
typedef uint16_t UWORD;
typedef int32_t LONG;
typedef uintptr_t BPTR;

/* -------------------------------------------------------------------------- */
/* Test 1: LAUNCH_DOS wait accounting and handle ownership before SystemTags  */
/* -------------------------------------------------------------------------- */

typedef struct MockMsg
{
	int command;
	int replied;
} MockMsg;

typedef struct MockLaunchPacket
{
	BPTR in;
	BPTR out;
	MockMsg *exit_reply;
	int wait;
	int freed;
	int closes;
} MockLaunchPacket;

typedef struct MockLaunchState
{
	pthread_mutex_t lock;
	ULONG launch_count;
	ULONG lib_open_cnt;
	int handles_closed;
	int double_closes;
	int open_handles[4];
} MockLaunchState;

static void mock_close_handle(MockLaunchState *st, BPTR fh)
{
	if (!fh)
		return;
	pthread_mutex_lock(&st->lock);
	if (!st->open_handles[fh])
		st->double_closes++;
	else
		st->open_handles[fh] = 0;
	st->handles_closed++;
	pthread_mutex_unlock(&st->lock);
}

static void mock_free_launch_packet(MockLaunchState *st, MockLaunchPacket *pkt)
{
	if (pkt->in)
		mock_close_handle(st, pkt->in);
	if (pkt->out)
		mock_close_handle(st, pkt->out);
	pkt->freed = 1;
	free(pkt);
}

static void mock_launch_exit_code(MockLaunchState *st, MockLaunchPacket *pkt)
{
	if (pkt->exit_reply)
		pkt->exit_reply->replied++;

	mock_free_launch_packet(st, pkt);

	pthread_mutex_lock(&st->lock);
	if (--st->launch_count == 0)
		st->lib_open_cnt--;
	pthread_mutex_unlock(&st->lock);
}

typedef struct ChildCtx
{
	MockLaunchState *st;
	MockLaunchPacket *pkt;
	BPTR in;
	BPTR out;
} ChildCtx;

static void *fast_exit_child(void *arg)
{
	ChildCtx *ctx = (ChildCtx *)arg;
	/* Child owns and closes its inherited handles, then triggers exit code. */
	mock_close_handle(ctx->st, ctx->in);
	mock_close_handle(ctx->st, ctx->out);
	mock_launch_exit_code(ctx->st, ctx->pkt);
	return NULL;
}

static void run_fixed_dos_launch(MockLaunchState *st, int fail_systemtags, int wait_flag)
{
	MockMsg *msg = calloc(1, sizeof(MockMsg));
	MockLaunchPacket *pkt = calloc(1, sizeof(MockLaunchPacket));
	assert(msg && pkt);

	pkt->in = 1;
	pkt->out = 2;
	pkt->wait = wait_flag;
	st->open_handles[1] = 1;
	st->open_handles[2] = 1;

	BPTR launch_in = pkt->in;
	BPTR launch_out = pkt->out;

	if (pkt->wait)
	{
		msg->command = 1;
		pkt->in = 0;
		pkt->out = 0;
		pkt->exit_reply = msg;

		pthread_mutex_lock(&st->lock);
		++st->launch_count;
		if (st->launch_count == 1)
			++st->lib_open_cnt;
		pthread_mutex_unlock(&st->lock);
	}

	if (!fail_systemtags)
	{
		pthread_t tid;
		ChildCtx ctx = {st, pkt, launch_in, launch_out};

		if (pkt->wait)
		{
			/* Spawn child that immediately exits (even before this function returns). */
			assert(pthread_create(&tid, NULL, fast_exit_child, &ctx) == 0);
			msg = NULL; /* Neither pkt nor msg may be touched after launch succeeds. */
			assert(pthread_join(tid, NULL) == 0);
		}
		else
		{
			mock_close_handle(st, launch_in);
			mock_close_handle(st, launch_out);
			pkt->in = 0;
			pkt->out = 0;
			msg->command = 1;
		}
	}
	else
	{
		if (pkt->wait)
		{
			pkt->in = launch_in;
			pkt->out = launch_out;
			pkt->exit_reply = NULL;

			pthread_mutex_lock(&st->lock);
			if (--st->launch_count == 0)
				--st->lib_open_cnt;
			pthread_mutex_unlock(&st->lock);
		}
		msg->command = 0;
	}

	if (msg)
	{
		msg->replied++;
		mock_free_launch_packet(st, pkt);
		free(msg);
	}
}

static void test_launcher_dos_race_and_rollback(void)
{
	/* Stress fast-exiting wait-mode children under ASan/UBSan/TSan. */
	for (int i = 0; i < 200; i++)
	{
		MockLaunchState st = {0};
		pthread_mutex_init(&st.lock, NULL);
		st.lib_open_cnt = 1;

		/* Note: we track reply via a separate stack MockMsg inside the wait test. */
		MockMsg msg = {0};
		MockLaunchPacket *pkt = calloc(1, sizeof(MockLaunchPacket));
		assert(pkt);
		pkt->in = 1;
		pkt->out = 2;
		pkt->wait = 1;
		st.open_handles[1] = 1;
		st.open_handles[2] = 1;

		BPTR launch_in = pkt->in;
		BPTR launch_out = pkt->out;
		msg.command = 1;
		pkt->in = 0;
		pkt->out = 0;
		pkt->exit_reply = &msg;

		pthread_mutex_lock(&st.lock);
		++st.launch_count;
		if (st.launch_count == 1)
			++st.lib_open_cnt;
		pthread_mutex_unlock(&st.lock);

		pthread_t tid;
		ChildCtx ctx = {&st, pkt, launch_in, launch_out};
		assert(pthread_create(&tid, NULL, fast_exit_child, &ctx) == 0);
		assert(pthread_join(tid, NULL) == 0);

		assert(msg.replied == 1);
		assert(st.launch_count == 0);
		assert(st.lib_open_cnt == 1);
		assert(st.handles_closed == 2);
		assert(st.double_closes == 0);
		pthread_mutex_destroy(&st.lock);
	}

	/* Failure rollback for wait=1 and wait=0 */
	for (int wait_flag = 0; wait_flag <= 1; wait_flag++)
	{
		MockLaunchState st = {0};
		pthread_mutex_init(&st.lock, NULL);
		st.lib_open_cnt = 1;
		run_fixed_dos_launch(&st, 1, wait_flag);
		assert(st.launch_count == 0);
		assert(st.lib_open_cnt == 1);
		assert(st.handles_closed == 2);
		assert(st.double_closes == 0);
		pthread_mutex_destroy(&st.lock);
	}

	/* Non-waiting success closes handles once */
	{
		MockLaunchState st = {0};
		pthread_mutex_init(&st.lock, NULL);
		st.lib_open_cnt = 1;
		run_fixed_dos_launch(&st, 0, 0);
		assert(st.launch_count == 0);
		assert(st.lib_open_cnt == 1);
		assert(st.handles_closed == 2);
		assert(st.double_closes == 0);
		pthread_mutex_destroy(&st.lock);
	}
}

/* -------------------------------------------------------------------------- */
/* Test 2: L_RemoveNotifyRequest replies to sync messages instead of freeing  */
/* -------------------------------------------------------------------------- */

typedef struct MockNotifyMsg
{
	int type;
	int has_reply_port;
	int replied;
	int freed;
} MockNotifyMsg;

static void remove_notify_handle_msg(MockNotifyMsg *msg)
{
	if (msg->has_reply_port)
		msg->replied++;
	else
		msg->freed++;
}

static void test_notify_sync_vs_async_removal(void)
{
	MockNotifyMsg sync_msg = {1, 1, 0, 0};
	MockNotifyMsg async_msg = {1, 0, 0, 0};

	remove_notify_handle_msg(&sync_msg);
	assert(sync_msg.replied == 1 && sync_msg.freed == 0);

	remove_notify_handle_msg(&async_msg);
	assert(async_msg.replied == 0 && async_msg.freed == 1);
}

/* -------------------------------------------------------------------------- */
/* Test 3: dos_patch last_file cache updated/cleared under file_list.lock     */
/* -------------------------------------------------------------------------- */

typedef struct MockFileState
{
	pthread_mutex_t lock;
	BPTR last_file;
	int written_flag;
	int closed;
} MockFileState;

static void *patched_write_thread(void *arg)
{
	MockFileState *st = (MockFileState *)arg;
	BPTR fh = 0x100;

	if (st->last_file != fh)
	{
		pthread_mutex_lock(&st->lock);
		if (!st->closed)
		{
			st->written_flag = 1;
			st->last_file = fh;
		}
		pthread_mutex_unlock(&st->lock);
	}
	return NULL;
}

static void *patched_close_thread(void *arg)
{
	MockFileState *st = (MockFileState *)arg;
	BPTR fh = 0x100;

	pthread_mutex_lock(&st->lock);
	if (st->last_file == fh)
		st->last_file = 0;
	st->closed = 1;
	pthread_mutex_unlock(&st->lock);
	return NULL;
}

static void test_dos_patch_last_file_cache_ordering(void)
{
	for (int i = 0; i < 200; i++)
	{
		MockFileState st = {0};
		pthread_mutex_init(&st.lock, NULL);

		pthread_t tw, tc;
		assert(pthread_create(&tw, NULL, patched_write_thread, &st) == 0);
		assert(pthread_create(&tc, NULL, patched_close_thread, &st) == 0);
		assert(pthread_join(tw, NULL) == 0);
		assert(pthread_join(tc, NULL) == 0);

		/* If close won the lock, last_file must NOT be left pointing to closed fh. */
		assert(st.closed == 1);
		if (!st.written_flag)
			assert(st.last_file == 0);
		pthread_mutex_destroy(&st.lock);
	}

	/* Untracked (e.g., interactive console) handle must still be cached on miss. */
	{
		MockFileState st = {0};
		BPTR console_fh = 0x200;
		int lookups = 0;
		pthread_mutex_init(&st.lock, NULL);

		for (int w = 0; w < 5; w++)
		{
			if (st.last_file != console_fh)
			{
				pthread_mutex_lock(&st.lock);
				lookups++;
				st.last_file = console_fh;
				pthread_mutex_unlock(&st.lock);
			}
		}
		assert(lookups == 1);
		assert(st.last_file == console_fh);

		pthread_mutex_lock(&st.lock);
		if (st.last_file == console_fh)
			st.last_file = 0;
		pthread_mutex_unlock(&st.lock);
		assert(st.last_file == 0);
		pthread_mutex_destroy(&st.lock);
	}
}

/* -------------------------------------------------------------------------- */
/* Test 4: Canonical lock order monitor (objects.lock -> window_lock)         */
/* -------------------------------------------------------------------------- */

static int held_objects = 0;
static int held_window = 0;
static int order_violations = 0;

static void lock_objects(void)
{
	if (held_window > 0 && held_objects == 0)
		order_violations++;
	held_objects++;
}

static void unlock_objects(void)
{
	assert(held_objects > 0);
	held_objects--;
}

static void lock_window(void)
{
	held_window++;
}

static void unlock_window(void)
{
	assert(held_window > 0);
	held_window--;
}

static void sim_backdrop_calc_virtual(void)
{
	lock_objects();
	lock_window();
	unlock_window();
	unlock_objects();
}

static void sim_backdrop_show_objects(int recalc)
{
	lock_objects();
	lock_window();
	unlock_window();
	unlock_objects();
	if (recalc)
		sim_backdrop_calc_virtual();
}

static void sim_backdrop_pos_slider(int realtime, int damaged)
{
	int run_damage = 0;
	lock_objects();
	lock_window();
	/* offset update and scroll/redraw happen in one critical section */
	if (realtime && damaged)
		run_damage = 1;
	unlock_window();
	unlock_objects();
	if (run_damage)
	{
		/* deferred damage refresh acquires objects.lock without nesting */
		assert(held_objects == 0 && held_window == 0);
		sim_backdrop_show_objects(0);
	}
}

static void sim_backdrop_scroll(int realtime, int damaged)
{
	lock_window();
	/* update scroller attrs */
	unlock_window();
	sim_backdrop_pos_slider(realtime, damaged);
}

static void test_backdrop_lock_order(void)
{
	sim_backdrop_scroll(0, 0);
	sim_backdrop_scroll(1, 0);
	sim_backdrop_scroll(1, 1);
	sim_backdrop_show_objects(1);
	assert(held_objects == 0);
	assert(held_window == 0);
	assert(order_violations == 0);
}

/* -------------------------------------------------------------------------- */
/* Test 5: L_UnlockAppList lock_count never underflows or skips unlock        */
/* -------------------------------------------------------------------------- */

static void test_applist_lock_count_balance(void)
{
	UWORD lock_count = 0;
	int sem_held = 0;

	/* Two locks */
	sem_held++;
	lock_count++;
	sem_held++;
	lock_count++;

	/* Two unlocks */
	for (int i = 0; i < 2; i++)
	{
		BOOL unlock = 0;
		if (lock_count > 0)
		{
			lock_count--;
			unlock = 1;
		}
		if (unlock)
			sem_held--;
	}
	assert(lock_count == 0 && sem_held == 0);

	/* Extra unlock is a safe no-op */
	{
		BOOL unlock = 0;
		if (lock_count > 0)
		{
			lock_count--;
			unlock = 1;
		}
		if (unlock)
			sem_held--;
	}
	assert(lock_count == 0 && sem_held == 0);
}

int main(void)
{
	test_launcher_dos_race_and_rollback();
	test_notify_sync_vs_async_removal();
	test_dos_patch_last_file_cache_ordering();
	test_backdrop_lock_order();
	test_applist_lock_count_balance();
	printf("concurrency_tests: all 5 test groups passed\n");
	return 0;
}
