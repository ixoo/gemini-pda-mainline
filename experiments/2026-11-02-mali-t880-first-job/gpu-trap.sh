#!/bin/bash
# SPDX-License-Identifier: MIT
# gpu-trap.sh: trace GPU jobs and speeds in memory; the first "gpu sched timeout" freezes it. Gone at power-off. gpu-trap.py reads it.
cd /sys/kernel/tracing || exit 1
echo 0 >tracing_on; echo nop >current_tracer; echo mono >trace_clock; echo 4096 >buffer_size_kb; echo >trace
T='traceoff:1 if msg ~ "*gpu sched timeout*"'
echo "!$T" >events/printk/console/trigger 2>/dev/null
echo "$T" >events/printk/console/trigger || exit 1
echo 'dev_name ~ "*gpu*"' >events/devfreq/devfreq_frequency/filter
for e in queue run "done"; do echo 1 >events/gpu_scheduler/drm_sched_job_$e/enable; done
echo 1 >events/devfreq/devfreq_frequency/enable; echo 1 >events/printk/console/enable; echo 1 >tracing_on
cat tracing_on; grep -v "^#" events/printk/console/trigger
