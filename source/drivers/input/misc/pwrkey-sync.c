// SPDX-License-Identifier: GPL-2.0
/*
 * pwrkey-sync.c
 *
 * Copyright (c) 2024 Juhyung Park
 *
 * This software driver listens to power button events and performs sync when
 * it's held down for long.
 *
 * This is to minimize data corruption when the system is not responding and
 * the user wants to initiate a forced reboot.
 *
 * Additionally, it can forcefully trigger a kernel panic to help debugging a
 * kernel issue further by storing its log to something like pstore before the
 * hardware resets itself.
 */

#define pr_fmt(fmt) "pwrkey-sync: " fmt

#include <linux/module.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/suspend.h>
#include <linux/sysrq.h>
#include <linux/input.h>
#include <linux/fs.h>

struct pwrkey_sync_handle {
	struct input_handle input;
	struct delayed_work sync;
#ifdef CONFIG_INPUT_PWRKEY_SYNC_PANIC
	struct delayed_work panic_work;
#endif
};

static void pwrkey_sync_work(struct work_struct *unused)
{
	pr_info("%s triggered\n", __func__);

	/* Never change the global SysRq mask for a single input event. */
#ifdef MODULE
	handle_sysrq('s');
#else
	emergency_sync();
#endif
	msleep(100);
	ksys_sync_helper();
}

#ifdef CONFIG_INPUT_PWRKEY_SYNC_PANIC
static void pwrkey_sync_panic_work(struct work_struct *unused)
{
	pr_info("%s triggered\n", __func__);
	pwrkey_sync_work(NULL);
	handle_sysrq('u');
	pwrkey_sync_work(NULL);
	handle_sysrq('d');
	handle_sysrq('l');
	handle_sysrq('w');
	panic("Power key is held down for "
	      __stringify(CONFIG_INPUT_PWRKEY_SYNC_PANIC_DELAY) "ms");
}
#endif

static void pwrkey_sync_input_event(struct input_handle *handle,
				    unsigned int type, unsigned int code, int value)
{
	struct pwrkey_sync_handle *key =
		container_of(handle, struct pwrkey_sync_handle, input);

	if (type != EV_KEY || code != KEY_POWER)
		return;

	switch (value) {
	case 0:
		/* UP */
		cancel_delayed_work(&key->sync);
#ifdef CONFIG_INPUT_PWRKEY_SYNC_PANIC
		cancel_delayed_work(&key->panic_work);
#endif
		break;
	case 1:
		/* DOWN */
		queue_delayed_work(system_highpri_wq, &key->sync,
				   msecs_to_jiffies(CONFIG_INPUT_PWRKEY_SYNC_DELAY));
#ifdef CONFIG_INPUT_PWRKEY_SYNC_PANIC
		queue_delayed_work(system_highpri_wq, &key->panic_work,
				   msecs_to_jiffies(CONFIG_INPUT_PWRKEY_SYNC_PANIC_DELAY));
#endif
		break;
	}
}

static void pwrkey_sync_unregister(struct pwrkey_sync_handle *key)
{
	input_unregister_handle(&key->input);
	cancel_delayed_work_sync(&key->sync);
#ifdef CONFIG_INPUT_PWRKEY_SYNC_PANIC
	cancel_delayed_work_sync(&key->panic_work);
#endif
	kfree(key);
}

static int pwrkey_sync_input_connect(struct input_handler *handler,
				     struct input_dev *dev, const struct input_device_id *id)
{
	struct pwrkey_sync_handle *key;
	struct input_handle *handle;
	int error;

	key = kzalloc(sizeof(*key), GFP_KERNEL);
	if (!key)
		return -ENOMEM;

	INIT_DELAYED_WORK(&key->sync, pwrkey_sync_work);
#ifdef CONFIG_INPUT_PWRKEY_SYNC_PANIC
	INIT_DELAYED_WORK(&key->panic_work, pwrkey_sync_panic_work);
#endif
	handle = &key->input;
	handle->dev = dev;
	handle->handler = handler;
	handle->name = "pwrkey_sync";

	error = input_register_handle(handle);
	if (error) {
		kfree(key);
		return error;
	}

	error = input_open_device(handle);
	if (error) {
		pwrkey_sync_unregister(key);
		return error;
	}
	pr_info("%s found and connected!\n", dev->name);
	return 0;
}

static void pwrkey_sync_input_disconnect(struct input_handle *handle)
{
	struct pwrkey_sync_handle *key =
		container_of(handle, struct pwrkey_sync_handle, input);

	input_close_device(handle);
	pwrkey_sync_unregister(key);
}

static const struct input_device_id pwrkey_sync_ids[] = {
	{
		.flags = INPUT_DEVICE_ID_MATCH_EVBIT | INPUT_DEVICE_ID_MATCH_KEYBIT,
		.evbit = { BIT_MASK(EV_KEY) },
		.keybit = { [BIT_WORD(KEY_POWER)] = BIT_MASK(KEY_POWER) },
	},
	{},
};

static struct input_handler pwrkey_sync_input_handler = {
	.event = pwrkey_sync_input_event,
	.connect = pwrkey_sync_input_connect,
	.disconnect = pwrkey_sync_input_disconnect,
	.name = "pwrkey_sync_handler",
	.id_table = pwrkey_sync_ids,
};

static int __init pwrkey_sync_init(void)
{
	int ret;

	ret = input_register_handler(&pwrkey_sync_input_handler);
	if (ret) {
		pr_err("Failed to register input listener: %d\n", ret);
		return ret;
	}

	return 0;
}

static void __exit pwrkey_sync_exit(void)
{
	input_unregister_handler(&pwrkey_sync_input_handler);
}

module_init(pwrkey_sync_init);
module_exit(pwrkey_sync_exit);

MODULE_DESCRIPTION("Trigger a sync on power button events");
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Juhyung Park");
