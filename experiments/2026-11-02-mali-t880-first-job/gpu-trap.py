# SPDX-License-Identifier: MIT
"""Reads the frozen trace: who sent the slow jobs, how long they ran, at which speed."""
import re,sys
q={};run={};f='?';out=[];last=0
for l in open('/sys/kernel/tracing/trace'):
    m=re.match(r'\s*(.+)-(\d+)\s+\[\d+\]\s+\S+\s+([0-9.]+): (\w+): (.*)',l)
    if not m: continue
    c,pid,t,e,a=m[1],m[2],float(m[3]),m[4],m[5]; last=t
    if e=='devfreq_frequency': f=int(re.search(r'freq=(\d+)',a)[1])//1000000
    elif e=='console' and 'panfrost' in a: print('LOG',t,a[:130])
    elif e.startswith('drm_sched_job'):
        x=re.search(r'fence=(\d+:\d+)',a)[1]
        if e.endswith('queue'): q[x]=(t,c,pid)
        elif e.endswith('run'): run[x]=(t,f,re.search(r'ring=(\w+)',a)[1])
        elif x in run: s=run.pop(x); out.append((t-s[0],s,q.get(x)))
print('frozen at',last,'tracing_on',open('/sys/kernel/tracing/tracing_on').read().strip(),'jobs',len(out))
for d,s,w in sorted(out,key=lambda o:-o[0])[:10]: print('%.0f ms'%(d*1e3),s,w)
for x,s in run.items(): print('still running %.0f ms'%((last-s[0])*1e3),s,q.get(x))
