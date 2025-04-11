/****************************************************************************
**
** SPDX-License-Identifier: BSD-2-Clause-Patent
**
** SPDX-FileCopyrightText: Copyright (c) 2025 SoftAtHome
**
** Redistribution and use in source and binary forms, with or
** without modification, are permitted provided that the following
** conditions are met:
**
** 1. Redistributions of source code must retain the above copyright
** notice, this list of conditions and the following disclaimer.
**
** 2. Redistributions in binary form must reproduce the above
** copyright notice, this list of conditions and the following
** disclaimer in the documentation and/or other materials provided
** with the distribution.
**
** Subject to the terms and conditions of this license, each
** copyright holder and contributor hereby grants to those receiving
** rights under this license a perpetual, worldwide, non-exclusive,
** no-charge, royalty-free, irrevocable (except for failure to
** satisfy the conditions of this license) patent license to make,
** have made, use, offer to sell, sell, import, and otherwise
** transfer this software, where such license applies only to those
** patent claims, already acquired or hereafter acquired, licensable
** by such copyright holder or contributor that are necessarily
** infringed by:
**
** (a) their Contribution(s) (the licensed copyrights of copyright
** holders and non-copyrightable additions of contributors, in
** source or binary form) alone; or
**
** (b) combination of their Contribution(s) with the work of
** authorship to which such Contribution(s) was added by such
** copyright holder or contributor, if, at the time the Contribution
** is added, such addition causes such combination to be necessarily
** infringed. The patent license shall not apply to any other
** combinations which include the Contribution.
**
** Except as expressly stated above, no rights or licenses from any
** copyright holder or contributor is granted under this license,
** whether expressly, by implication, estoppel or otherwise.
**
** DISCLAIMER
**
** THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND
** CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
** INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
** MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
** DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS OR
** CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
** SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
** LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF
** USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED
** AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
** LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN
** ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
** POSSIBILITY OF SUCH DAMAGE.
**
****************************************************************************/

#include "reboot.h"
#include "reboot_temperature.h"
#include <debug/sahtrace.h>
#include <debug/sahtrace_macros.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <amxc/amxc.h>
#include <amxd/amxd_transaction.h>

static amxd_status_t reboot_dm_add_instance(amxd_object_t* object, const reboot_info_t* reboot_info) {
    amxd_status_t retval = amxd_status_unknown_error;
    amxd_trans_t trans;
    amxd_trans_init(&trans);

    when_null(reboot_info, exit);
    amxd_trans_set_attr(&trans, amxd_tattr_change_ro, true);
    amxd_trans_select_object(&trans, object);
    amxd_trans_add_inst(&trans, 0, NULL);
    amxd_trans_set_value(amxc_ts_t, &trans, DM_REBOOT_INSTANCE_TIMESTAMP_NAME, reboot_info_get_timestamp(reboot_info));
    amxd_trans_set_value(cstring_t, &trans, DM_REBOOT_INSTANCE_CAUSE_NAME, reboot_info_get_cause(reboot_info));
    amxd_trans_set_value(cstring_t, &trans, DM_REBOOT_INSTANCE_REASON_NAME, reboot_info_get_reason(reboot_info));
    amxd_trans_set_value(bool, &trans, DM_REBOOT_INSTANCE_FIRMWARE_UPDATED_NAME, reboot_info_is_firmware_update(reboot_info));
    retval = amxd_trans_apply(&trans, reboot_get_dm());

exit:
    amxd_trans_clean(&trans);
    return retval;
}

amxd_status_t reboot_dm_add_entry(reboot_info_t* reboot_info) {
    amxd_status_t status = amxd_status_invalid_arg;
    uint32_t boot_count = 0;
    uint32_t max_count = 0;
    amxd_object_t* obj_template = NULL;
    amxd_trans_t trans;
    amxc_string_t bootcycle_value;
    cstring_t bootcycle = NULL;
    const char* reason = NULL;
    amxd_object_t* object = amxd_dm_findf(reboot_get_dm(), DM_REBOOT_ROOT_PATH);

    amxc_string_init(&bootcycle_value, 0);

    when_null(reboot_info, exit);

    boot_count = amxd_object_get_value(uint32_t, object, DM_REBOOT_BOOT_COUNT_NAME, NULL);
    max_count = amxd_object_get_value(uint32_t, object, DM_REBOOT_MAX_REBOOT_ENTRIES_NAME, NULL);

    amxd_trans_init(&trans);
    amxd_trans_select_object(&trans, object);
    amxd_trans_set_attr(&trans, amxd_tattr_change_ro, true);
    amxd_trans_set_value(uint32_t, &trans, DM_REBOOT_BOOT_COUNT_NAME, boot_count + 1);
    reason = reboot_info_get_reason(reboot_info);

    if((NULL != reason)
       && (0 == strncmp(reason, HARDWARE_WATCHDOG, strlen(HARDWARE_WATCHDOG)))) {
        uint32_t watchdog_count = amxd_object_get_value(uint32_t, object, DM_REBOOT_WATCHDOG_BOOT_COUNT_NAME, NULL);

        amxd_trans_set_value(uint32_t, &trans, DM_REBOOT_WATCHDOG_BOOT_COUNT_NAME, watchdog_count + 1);
    }

    amxc_string_setf(&bootcycle_value, "%s" DM_REBOOT_CURRENT_BOOTCYCLE_NAME, reboot_get_vendor_prefix());
    bootcycle = amxd_object_get_value(cstring_t, object, amxc_string_get(&bootcycle_value, 0), NULL);
    if(NULL != bootcycle) {
        if(0 == strcmp("Cold", bootcycle)) {
            uint32_t cold_boot_count = amxd_object_get_value(uint32_t, object, DM_REBOOT_COLD_BOOT_COUNT_NAME, NULL);

            amxd_trans_set_value(uint32_t, &trans, DM_REBOOT_COLD_BOOT_COUNT_NAME, cold_boot_count + 1);
        } else if(0 == strcmp("Warm", bootcycle)) {
            uint32_t warm_boot_count = amxd_object_get_value(uint32_t, object, DM_REBOOT_WARM_BOOT_COUNT_NAME, NULL);

            amxd_trans_set_value(uint32_t, &trans, DM_REBOOT_WARM_BOOT_COUNT_NAME, warm_boot_count + 1);
        }
    }

    status = amxd_trans_apply(&trans, reboot_get_dm());
    when_failed_trace(status, exit, ERROR, "Failed to update Reboot");

    obj_template = amxd_object_get_child(object, "Reboot");
    if(max_count == amxd_object_get_instance_count(obj_template)) {
        amxd_trans_t transaction;
        amxd_object_t* obj = amxc_container_of(amxd_object_first_instance(obj_template), amxd_object_t, it);

        amxd_trans_init(&transaction);
        amxd_trans_set_attr(&transaction, amxd_tattr_change_ro, true);
        amxd_trans_select_object(&transaction, obj_template);
        amxd_trans_del_inst(&transaction, amxd_object_get_index(obj), NULL);
        status = amxd_trans_apply(&transaction, reboot_get_dm());
        if(amxd_status_ok != status) {
            SAH_TRACEZ_WARNING(ME, "Failed to remove the last reboot reason (id=%u)", amxd_object_get_index(obj));
        }

        amxd_trans_clean(&transaction);
    }

    status = reboot_dm_add_instance(obj_template, reboot_info);

exit:
    amxd_trans_clean(&trans);
    amxc_string_clean(&bootcycle_value);
    free(bootcycle);
    return status;
}

amxd_status_t reboot_dm_remove_all_reboots(amxd_object_t* object) {

    amxd_status_t ret_status = amxd_status_unknown_error;
    amxd_object_t* obj_history = NULL;
    amxd_trans_t trans;

    amxd_trans_init(&trans);

    when_null(object, exit);

    amxd_trans_set_attr(&trans, amxd_tattr_change_ro, true);
    amxd_trans_select_object(&trans, object);
    obj_history = amxd_object_get_child(object, "Reboot");
    amxd_trans_select_object(&trans, obj_history);
    amxd_object_for_each(instance, it, obj_history) {
        amxd_object_t* inst = amxc_llist_it_get_data(it, amxd_object_t, it);
        amxd_trans_del_inst(&trans, amxd_object_get_index(inst), NULL);
    }
    ret_status = amxd_trans_apply(&trans, reboot_get_dm());

exit:
    amxd_trans_clean(&trans);
    return ret_status;
}

amxd_status_t reboot_dm_remove_reboot(amxd_object_t* reboot) {
    amxd_status_t ret_status = amxd_status_ok;

    when_null_status(reboot, exit, ret_status = amxd_status_object_not_found);
    amxd_object_delete(&reboot);

exit:
    return ret_status;
}

static amxc_ts_t subtract_offset(const amxc_ts_t ts, double offset) {
    amxc_ts_t result = ts;

    int64_t seconds = (int64_t) offset;
    int32_t nanoseconds = (int32_t) ((offset - seconds) * 1e9);

    result.sec -= seconds;
    result.nsec -= nanoseconds;

    if(result.nsec < 0) {
        result.nsec += 1e9;
        result.sec--;
    }

    return result;
}

amxd_status_t reboot_dm_update_last_entry_timestamp(double offset) {
    char updated_ts_str[40];
    char stored_ts_str[40];
    uint32_t boot_count = 0;
    amxc_llist_it_t* last_it = NULL;
    amxd_object_t* object = NULL;
    amxd_object_t* obj_template = NULL;
    amxd_trans_t trans;
    amxc_ts_t* stored_ts = NULL;
    amxc_ts_t updated_ts = {0};
    amxd_status_t ret_status = amxd_status_unknown_error;

    amxd_trans_init(&trans);

    object = amxd_dm_findf(reboot_get_dm(), DM_REBOOT_ROOT_PATH);
    when_null_trace(object, exit, ERROR, "Can't find Reboot.");

    obj_template = amxd_object_get_child(object, "Reboot");
    when_null_trace(obj_template, exit, ERROR, "Can't find Reboot.Reboot[]");

    boot_count = amxd_object_get_instance_count(obj_template);
    when_true_trace(boot_count == 0, exit, ERROR, " Reboot.Reboot[] is empty");

    last_it = amxc_llist_get_last(&obj_template->instances);
    when_null_trace(last_it, exit, ERROR, "Can't find Reboot.Reboot[] last entry");

    amxd_object_t* obj = amxc_container_of(last_it, amxd_object_t, it);
    when_null_trace(obj, exit, ERROR, "Can't find Reboot.Reboot[n] object");

    stored_ts = amxc_var_get_amxc_ts_t(amxd_object_get_param_value(obj, DM_REBOOT_INSTANCE_TIMESTAMP_NAME));
    when_null_trace(stored_ts, exit, ERROR, "Can't find Reboot.Reboot[n].Timestamp object");

    updated_ts = subtract_offset(*stored_ts, offset);

    amxc_ts_format(&updated_ts, updated_ts_str, 40);
    amxc_ts_format(stored_ts, stored_ts_str, 40);

    amxd_trans_set_attr(&trans, amxd_tattr_change_ro, true);
    amxd_trans_select_object(&trans, obj);
    amxd_trans_set_value(amxc_ts_t, &trans, DM_REBOOT_INSTANCE_TIMESTAMP_NAME, &updated_ts);
    ret_status = amxd_trans_apply(&trans, reboot_get_dm());
    when_true_trace(ret_status != amxd_status_ok, exit, ERROR, "Failed to update Reboot.Reboot[n].Timestamp (trans apply)");

    SAH_TRACEZ_INFO(ME, "Reboot.Reboot[n].Timestamp has been updqted from %s to %s", stored_ts_str, updated_ts_str);

exit:
    free(stored_ts);
    amxd_trans_clean(&trans);
    return ret_status;
}
