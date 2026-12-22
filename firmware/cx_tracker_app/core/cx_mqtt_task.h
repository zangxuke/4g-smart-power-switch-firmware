/**  @file
  ntrip_rtk_demo.h

  @brief
  This file is used to define ntrip rtk demo for different Quectel Project.

*/

/*================================================================
  Copyright (c) 2020 Quectel Wireless Solution, Co., Ltd.  All Rights Reserved.
  Quectel Wireless Solution Proprietary and Confidential.
=================================================================*/
/*=================================================================

                        EDIT HISTORY FOR MODULE

This section contains comments describing changes made to the module.
Notice that changes are listed in reverse chronological order.

WHEN              WHO         WHAT, WHERE, WHY
------------     -------     -------------------------------------------------------------------------------

=================================================================*/


#ifndef CX_MQTT_TASK_H
#define CX_MQTT_TASK_H


#include "qosa_sys.h"

#ifdef __cplusplus
extern "C" {
#endif


/*========================================================================
 *  Variable Definition
 *========================================================================*/

extern qosa_task_t cx_mqtt_task_handle;
extern qosa_msgq_t cx_mqtt_queue;
extern qosa_sem_t  cx_mqtt_sem;


/*========================================================================
 *  function Definition
 *========================================================================*/

extern int cx_mqtt_task_init(void);

#ifdef __cplusplus
} /*"C" */
#endif

#endif /* NTRIP_RTK_DEMO_H */


