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

/**********************************************************
* Include files
**********************************************************/

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "reboot.h"
#include "reboot_rpc_calls.h"

#include <amxd/amxd_object_event.h>
#include <amxd/amxd_transaction.h>
#include <debug/sahtrace.h>
#include <debug/sahtrace_macros.h>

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

static amxd_status_t reboot_get_reason_value(amxc_string_t* value, const cstring_t reasonID,
                                             const cstring_t process, const cstring_t custom) {
    amxd_status_t ret_status = amxd_status_unknown_error;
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

    return ret_status;
}

static amxd_status_t reboot_add_instance(const cstring_t reason) {
    amxd_status_t retval = amxd_status_unknown_error;
    amxc_ts_t ts;
    amxd_trans_t trans;

    when_null(reason, exit);

    amxc_ts_now(&ts);
    amxc_ts_to_local(&ts);

    amxd_trans_init(&trans);
    amxd_trans_set_attr(&trans, amxd_tattr_change_ro, true);
    amxd_trans_select_pathf(&trans, "Reboot.Reboot.");
    amxd_trans_add_inst(&trans, 0, NULL);
    amxd_trans_set_value(amxc_ts_t, &trans, "BootDate", &ts);
    amxd_trans_set_value(cstring_t, &trans, "BootReason", reason);
    retval = amxd_trans_apply(&trans, reboot_get_dm());
    amxd_trans_clean(&trans);
exit:
    return retval;
}

amxd_status_t _reboot(amxd_object_t* object, UNUSED amxd_function_t* func, amxc_var_t* args,
                      UNUSED amxc_var_t* ret) {
    amxd_status_t ret_status = amxd_status_unknown_error;

    const cstring_t reasonId = GET_CHAR(args, "Reason");
    const cstring_t process = GET_CHAR(args, "Process");
    const cstring_t custom = GET_CHAR(args, "Custom");

    uint32_t boot_count = 0;
    uint32_t max_count = 0;
    amxd_object_t* obj_template = NULL;
    amxd_trans_t trans;
    amxc_string_t reason_value;

    boot_count = amxd_object_get_value(uint32_t, object, "BootCounter", NULL);
    max_count = amxd_object_get_value(uint32_t, object, "MaximumNumberOfReboots", NULL);

    amxd_trans_init(&trans);
    amxd_trans_select_object(&trans, object);
    amxd_trans_set_attr(&trans, amxd_tattr_change_ro, true);
    amxd_trans_set_value(uint32_t, &trans, "BootCounter", boot_count + 1);

    if((NULL != reasonId) &&
       (0 == strcmp(reasonId, "watchdog"))) {
        uint32_t watchdog_count = amxd_object_get_value(uint32_t, object, "WatchdogRebootCounter",
                                                        NULL);
        amxd_trans_set_value(uint32_t, &trans, "WatchdogRebootCounter", watchdog_count + 1);
    }
    ret_status = amxd_trans_apply(&trans, reboot_get_dm());
    amxd_trans_clean(&trans);
    when_failed(ret_status, exit);

    amxc_string_init(&reason_value, 0);
    ret_status = reboot_get_reason_value(&reason_value, reasonId, process, custom);
    if(amxd_status_ok != ret_status) {
        SAH_TRACEZ_WARNING(ME, "Failed to make the reboot reason");
    }

    obj_template = amxd_object_get_child(object, "Reboot");
    if(max_count == amxd_object_get_instance_count(obj_template)) {
        amxd_object_t* obj = amxc_container_of(amxd_object_first_instance(obj_template),
                                               amxd_object_t, it);
        amxd_trans_init(&trans);
        amxd_trans_set_attr(&trans, amxd_tattr_change_ro, true);
        amxd_trans_select_object(&trans, obj_template);
        amxd_trans_del_inst(&trans, amxd_object_get_index(obj), NULL);
        ret_status = amxd_trans_apply(&trans, reboot_get_dm());
        if(amxd_status_ok != ret_status) {
            SAH_TRACEZ_WARNING(ME, "Failed to remove the last reboot reason (id=%u)", amxd_object_get_index(obj));
        }
        amxd_trans_clean(&trans);
    }
    ret_status = reboot_add_instance(amxc_string_get(&reason_value, 0));
    amxc_string_clean(&reason_value);

exit:
    return ret_status;
}

amxd_status_t _reset(UNUSED amxd_object_t* object, UNUSED amxd_function_t* func,
                     UNUSED amxc_var_t* args, UNUSED amxc_var_t* ret) {
    amxd_status_t ret_status = amxd_status_function_not_implemented;
    return ret_status;
}

amxd_status_t _shutdown(UNUSED amxd_object_t* object, UNUSED amxd_function_t* func,
                        UNUSED amxc_var_t* args, UNUSED amxc_var_t* ret) {
    amxd_status_t ret_status = amxd_status_function_not_implemented;
    return ret_status;
}

amxd_status_t _flush(amxd_object_t* object, UNUSED amxd_function_t* func, UNUSED amxc_var_t* args,
                     UNUSED amxc_var_t* ret) {
    amxd_status_t ret_status = amxd_status_unknown_error;
    amxd_object_t* obj_history = NULL;
    amxd_trans_t trans;

    amxd_trans_init(&trans);
    amxd_trans_set_attr(&trans, amxd_tattr_change_ro, true);
    amxd_trans_select_object(&trans, object);
    amxd_trans_set_value(uint32_t, &trans, "BootCounter", 0);
    amxd_trans_set_value(uint32_t, &trans, "WatchdogRebootCounter", 0);
    obj_history = amxd_object_get_child(object, "Reboot");
    amxd_trans_select_object(&trans, obj_history);
    amxd_object_for_each(instance, it, obj_history) {
        amxd_object_t* inst = amxc_llist_it_get_data(it, amxd_object_t, it);
        amxd_trans_del_inst(&trans, amxd_object_get_index(inst), NULL);
    }
    ret_status = amxd_trans_apply(&trans, reboot_get_dm());
    amxd_trans_clean(&trans);

    return ret_status;
}
