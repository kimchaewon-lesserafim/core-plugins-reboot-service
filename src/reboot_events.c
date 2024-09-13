/****************************************************************************
**
** SPDX-License-Identifier: BSD-2-Clause-Patent
**
** SPDX-FileCopyrightText: Copyright (c) 2023 SoftAtHome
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
#include <debug/sahtrace.h>
#include <debug/sahtrace_macros.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <yajl/yajl_gen.h>
#include <amxc/amxc.h>
#include <amxj/amxj_variant.h>
#include <amxd/amxd_transaction.h>
#define STR_EMPTY(_x) ((_x) == NULL || (_x)[0] == '\0')

typedef struct {
    const char* id;
    const char* value;
} reason_entry_t;

static reason_entry_t reason_tab[] = {
    {"unplanned", "Unplanned reboot - crash in \"%s\""},
    {"watchdog", "H/W watchdog restart"},
    {"overheated", "Overheated"},
    {"planned", "Planned reboot - initiated by \"%s\""},
    {"power", "Power lost"},
    {"unknown", "Unknown"}
};
static size_t reason_tab_sz = sizeof(reason_tab) / sizeof(reason_tab[0]);

static void reboot_get_reason_value(amxc_string_t* value, const cstring_t reasonID,
                                    const cstring_t process, const cstring_t custom) {
    const char* default_reason = "unknown";
    amxc_string_t template;
    size_t i = 0;

    if(NULL == reasonID) {
        reasonID = default_reason;
    }

    amxc_string_init(&template, 0);
    for(i = 0; i < reason_tab_sz; i++) {
        if(0 == strcmp(reason_tab[i].id, reasonID)) {
            amxc_string_set(&template, reason_tab[i].value);
            break;
        }
    }

    if(-1 != amxc_string_search(&template, "%s", 0)) {
        amxc_string_setf(value, amxc_string_get(&template, 0), (NULL == process) ? "" : process);
    } else {
        amxc_string_set(value, amxc_string_get(&template, 0));
    }
    if(NULL != custom) {
        amxc_string_appendf(value, " - %s", custom);
    }

    amxc_string_clean(&template);

    return;
}

static amxd_status_t reboot_add_instance(amxd_object_t* object, const cstring_t reason) {
    amxd_status_t retval = amxd_status_unknown_error;
    amxc_ts_t ts;
    amxd_trans_t trans;

    when_null(reason, exit);

    amxc_ts_now(&ts);
    amxc_ts_to_local(&ts);

    amxd_trans_init(&trans);
    amxd_trans_set_attr(&trans, amxd_tattr_change_ro, true);
    amxd_trans_select_object(&trans, object);
    amxd_trans_add_inst(&trans, 0, NULL);
    amxd_trans_set_value(amxc_ts_t, &trans, "BootDate", &ts);
    amxd_trans_set_value(cstring_t, &trans, "BootReason", reason);
    retval = amxd_trans_apply(&trans, reboot_get_dm());
    amxd_trans_clean(&trans);
exit:
    return retval;
}

static amxd_status_t reboot_add_entry(const cstring_t reasonId,
                                      const cstring_t process,
                                      const cstring_t custom) {
    amxd_status_t status = amxd_status_unknown_error;
    uint32_t boot_count = 0;
    uint32_t max_count = 0;
    amxd_object_t* obj_template = NULL;
    amxd_trans_t trans;
    amxc_string_t reason_value;
    amxc_string_t bootcycle_value;
    cstring_t bootcycle = NULL;
    amxd_object_t* object = amxd_dm_findf(reboot_get_dm(), "Reboot.");

    amxc_string_init(&reason_value, 0);
    amxc_string_init(&bootcycle_value, 0);
    boot_count = amxd_object_get_value(uint32_t, object, "BootCounter", NULL);
    max_count = amxd_object_get_value(uint32_t, object, "MaximumNumberOfReboots",
                                      NULL);

    amxd_trans_init(&trans);
    amxd_trans_select_object(&trans, object);
    amxd_trans_set_attr(&trans, amxd_tattr_change_ro, true);
    amxd_trans_set_value(uint32_t, &trans, "BootCounter", boot_count + 1);

    if((NULL != reasonId) &&
       (0 == strcmp(reasonId, "watchdog"))) {
        uint32_t watchdog_count = amxd_object_get_value(uint32_t, object,
                                                        "WatchdogRebootCounter",
                                                        NULL);
        amxd_trans_set_value(uint32_t, &trans, "WatchdogRebootCounter",
                             watchdog_count + 1);
    }

    amxc_string_setf(&bootcycle_value, "%sCurrentBootCycle", reboot_get_vendor_prefix());
    bootcycle = amxd_object_get_value(cstring_t, object, amxc_string_get(&bootcycle_value, 0), NULL);
    if(NULL != bootcycle) {
        if(0 == strcmp("Cold", bootcycle)) {
            uint32_t cold_boot_count = amxd_object_get_value(uint32_t, object, "ColdBootCount", NULL);

            amxd_trans_set_value(uint32_t, &trans, "ColdBootCount", cold_boot_count + 1);
            reasonId = "power"; // In case of cold boot reason id is always "power"
        } else if(0 == strcmp("Warm", bootcycle)) {
            uint32_t warm_boot_count = amxd_object_get_value(uint32_t, object, "WarmBootcount", NULL);

            amxd_trans_set_value(uint32_t, &trans, "WarmBootcount", warm_boot_count + 1);
        }
    }

    status = amxd_trans_apply(&trans, reboot_get_dm());
    when_failed_trace(status, exit, ERROR, "Failed to update Reboot");

    reboot_get_reason_value(&reason_value, reasonId, process, custom);

    obj_template = amxd_object_get_child(object, "Reboot");
    if(max_count == amxd_object_get_instance_count(obj_template)) {
        amxd_object_t* obj = amxc_container_of(amxd_object_first_instance(obj_template),
                                               amxd_object_t, it);
        amxd_trans_t transaction;

        amxd_trans_init(&transaction);
        amxd_trans_set_attr(&transaction, amxd_tattr_change_ro, true);
        amxd_trans_select_object(&transaction, obj_template);
        amxd_trans_del_inst(&transaction, amxd_object_get_index(obj), NULL);
        status = amxd_trans_apply(&transaction, reboot_get_dm());
        if(amxd_status_ok != status) {
            SAH_TRACEZ_WARNING(ME, "Failed to remove the last reboot reason (id=%u)",
                               amxd_object_get_index(obj));
        }

        amxd_trans_clean(&transaction);
    }

    status = reboot_add_instance(obj_template, amxc_string_get(&reason_value, 0));

exit:
    amxd_trans_clean(&trans);
    amxc_string_clean(&reason_value);
    amxc_string_clean(&bootcycle_value);
    free(bootcycle);
    return status;
}

static amxc_var_t* reboot_parse_json(const cstring_t filename) {
    variant_json_t* reader = NULL;
    amxc_var_t* data = NULL;
    int fd = -1;

    if(amxj_reader_new(&reader) != 0) {
        SAH_TRACEZ_WARNING(ME, "Failed to create json file reader");
        return NULL;
    }
    fd = open(filename, O_RDONLY);
    if(fd == -1) {
        SAH_TRACEZ_WARNING(ME, "Failed open file: %s", strerror(errno));
        goto out;
    }
    amxj_read(reader, fd);
    data = amxj_reader_result(reader);
    close(fd);
out:
    if(reader) {
        amxj_reader_delete(&reader);
    }

    return data;
}

static void handle_overheat(UNUSED const char* const event_name,
                            UNUSED const amxc_var_t* const event_data,
                            UNUSED void* const priv) {
    bool oh_status = GET_BOOL(event_data, "Status");
    amxc_var_t* args = NULL;
    const cstring_t filename = GET_CHAR(amxo_parser_get_config(reboot_get_parser(), "rbt_reason_file"), NULL);

    if(oh_status) {
        amxc_var_new(&args);
        amxc_var_set_type(args, AMXC_VAR_ID_HTABLE);
        amxc_var_add_key(cstring_t, args, "Reason", "overheated");
        reboot_json(args);
        amxc_var_delete(&args);
    } else if(!STR_EMPTY(filename) && (access(filename, F_OK) == 0)) {
        const cstring_t reasonId = NULL;
        args = reboot_parse_json(filename);
        if(args != NULL) {
            reasonId = GET_CHAR(args, "Reason");
            if(!STR_EMPTY(reasonId) && (strcmp(reasonId, "overheated") == 0)) {
                remove(filename);
            }
            amxc_var_delete(&args);
        }
    }
}

static void subscribe_temperature_alarm(amxb_bus_ctx_t* temp_ctx) {
    int rv = -1;

    when_null_trace(temp_ctx, exit, ERROR, "No TemperatureStatus bus context found");
    SAH_TRACEZ_INFO(ME, "TemperatureStatus object available, subscribe temperature alarm");
    rv = amxb_subscribe(temp_ctx, "TemperatureStatus.", "notification == 'HighTemperatureAlarm!'", handle_overheat, NULL);
    if(rv != 0) {
        SAH_TRACEZ_ERROR(ME, "TemperatureStatus subscribription failed");
    }
exit:
    return;
}

static void subscribe_temperature_alarm_cb(UNUSED const char* signame,
                                           UNUSED const amxc_var_t* const data,
                                           UNUSED void* const priv) {

    subscribe_temperature_alarm(amxb_be_who_has("TemperatureStatus."));
}

void _app_start(UNUSED const char* const event_name,
                UNUSED const amxc_var_t* const event_data,
                UNUSED void* const priv) {
    const cstring_t reasonId = "unknown";
    const cstring_t process = NULL;
    const cstring_t custom = NULL;
    amxc_var_t* args = NULL;
    const cstring_t rbt_filename = GET_CHAR(amxo_parser_get_config(reboot_get_parser(), "rbt_reason_file"), NULL);
    const cstring_t rst_filename = GET_CHAR(amxo_parser_get_config(reboot_get_parser(), "rst_reason_file"), NULL);
    const cstring_t filename = rbt_filename;
    amxd_object_t* object = amxd_dm_findf(reboot_get_dm(), "Reboot.");
    uint32_t boot_count = amxd_object_get_value(uint32_t, object, "BootCounter", NULL);
    amxb_bus_ctx_t* temp_ctx = amxb_be_who_has("TemperatureStatus.");

    if((boot_count == 0) && (filename != NULL) && (access(filename, F_OK) != 0)) {
        reasonId = "planned";
        process = "LocalFactoryReset";
        filename = rst_filename;
    }
    if(STR_EMPTY(filename)) {
        SAH_TRACEZ_WARNING(ME, "Reboot filename missing from config");
        return;
    }
    args = reboot_parse_json(filename);
    if(args != NULL) {
        reasonId = GET_CHAR(args, "Reason");
        process = GET_CHAR(args, "Process");
        custom = GET_CHAR(args, "Custom");
        remove(filename);
    }
    reboot_add_entry(reasonId, process, custom);
    if(args != NULL) {
        amxc_var_delete(&args);
    }
    /* Always remove all reason files */
    if((rst_filename != NULL) && (access(rst_filename, F_OK) == 0)) {
        remove(rst_filename);
    }
    if((rbt_filename != NULL) && (access(rbt_filename, F_OK) == 0)) {
        remove(rbt_filename);
    }

    if(temp_ctx == NULL) {
        int rv = -1;

        SAH_TRACEZ_INFO(ME, "TemperatureStatus object isn't available, wait for it");
        amxb_wait_for_object("TemperatureStatus.");

        rv = amxp_slot_connect_filtered(NULL, "^wait:TemperatureStatus\\.$", NULL, subscribe_temperature_alarm_cb, NULL);
        if(rv != 0) {
            SAH_TRACEZ_ERROR(ME, "Failed to wait for TemperatureStatus to be available");
        }
    } else {
        subscribe_temperature_alarm(temp_ctx);
    }
}
