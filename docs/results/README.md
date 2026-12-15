# Results

Files ending in `_final` come from one campaign on the final build (QNX 8.0, x86_64 QEMU/KVM, 4 vCPUs). Use these.

The older files are kept for history. Their tick-lateness numbers (`worst`, `missed`) can be too low: before the final build, one tick more than 10 ms late shifted the baseline used to judge later ticks, hiding delays that followed. The final build measures against a fixed 10 ms schedule and counts every deadline once (`score_ticks` in `qnx/safety.c`). In the unprotected configuration this changed the result from 4 missed deadlines to 257 of 2,001.
