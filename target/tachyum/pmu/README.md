# Tachyum PMU emulator

- The emulator lives in this directory; `pmu.c` and `counter.c` hold the counter
  and CSR model, `generator.c` the event source.
- It provides the support layer for the perf-events linux subsystem, and should
  cover most use cases for the perf utility.
- Unit tests are `tests/unit/test-tachyum-pmu.c`, run by `make check-unit`
  along with the rest of QEMU's unit tests. They used to be a separate
  CMake + googletest project under `tests/tachy/pmu/`, invoked by hand; see
  issue #391.

The rest of this file records the perf use cases the emulator was built to
support, with the output each produced.

## Supported perf use cases

- `perf stat ./program-under-test`
- `perf record ./program-under-test`
- `perf record -d -e cpu-cycles -c 200 ./program-under-test` - collect data sample every 200 increments of cpu cycles
- `perf report`
- `perf annotate` - basic branching supported
- `perf top`

### Perf call chain

```
gcc -fno-omit-frame-pointer -O0 -xc - -o test <<- EOM
#include <stdio.h>

int s = 0;

int check(int i, int j, int k, int l)
{
  return i+j+k+l==250;  
}

void insidek(int i, int j, int k)
{
  for (int l=0; l<150; l++)
    if (check(i,j,k,l))
      s++;
}

void insidej(int i, int j)
{
  for (int k=0; k<150; k++)
    insidek(i, j, k);
}

void insidei(int i)
{
  for (int j=0; j<150; j++)
    insidej(i, j);
}

void main(void)
{
  for (int i=0; i<150; i++)
    insidei(i);

  printf("Ahoj! %d\n", s);
}
EOM

perf record -e cpu-clock --call-graph fp ./test
perf report --call-graph --stdio -G
```

Result:

```
/home/root# perf report --call-graph --stdio
# To display the perf.data header info, please use --header/--header-only options.
#
#
# Total Lost Samples: 0
#
# Samples: 2K of event 'cpu-clock'
# Event count (approx.): 660000000
#
# Children      Self  Command  Shared Object      Symbol
# ........  ........  .......  .................  ..........................
#
    99.32%    92.05%  test     test               [.] insidek
            |
             --99.17%--insidek
                       |
                       |--91.89%--insidek
                       |
                        --7.27%--check

     7.27%     7.27%  test     test               [.] check
            |
            ---insidek
               check

     0.61%     0.45%  test     test               [.] insidej
            |
            ---insidej

     0.04%     0.04%  test     [kernel.kallsyms]  [k] v_khcall
     0.04%     0.04%  test     ld-2.33.so         [.] _dl_important_hwcaps
     0.04%     0.04%  test     ld-2.33.so         [.] memset
     0.04%     0.04%  test     libc-2.33.so       [.] malloc_hook_ini
     0.04%     0.00%  test     ld-2.33.so         [.] _dl_map_object_from_fd
     0.04%     0.00%  test     ld-2.33.so         [.] _dl_sysdep_start
     0.04%     0.00%  test     libc-2.33.so       [.] malloc
     0.04%     0.04%  test     ld-2.33.so         [.] call_init.part.0
     0.04%     0.00%  test     ld-2.33.so         [.] brk
     0.04%     0.04%  test     [kernel.kallsyms]  [k] unmap_page_range


#
# (Cannot load tips.txt file, please install perf!)
#
```

### Perf stat

- `perf stat ./test` imitates superscalar execution, with 1% branching mispredictions

```
Ahoj! 1959722

 Performance counter stats for './test':

          10462.26 msec task-clock                #    0.999 CPUs utilized
                54      context-switches          #    0.005 K/sec
                 0      cpu-migrations            #    0.000 K/sec
                46      page-faults               #    0.004 K/sec
        4829448808      cycles                    #    0.462 GHz
       19317848463      instructions              #    4.00  insn per cycle
        2414727068      branches                  #  230.804 M/sec
          24147236      branch-misses             #    1.00% of all branches

      10.471642525 seconds time elapsed

      10.425930000 seconds user
       0.039976000 seconds sys
```

### Perf multiplexing

```
gcc -fno-omit-frame-pointer -O0 -xc - -o sort <<- EOM
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#define ARRAY_LEN 30000

static struct timeval tm1;

static inline void start() {
    gettimeofday(&tm1, NULL);
}

static inline void stop() {
    struct timeval tm2;
    gettimeofday(&tm2, NULL);
    unsigned long long t = 1000 * (tm2.tv_sec - tm1.tv_sec) +\
                           (tm2.tv_usec - tm1.tv_usec) / 1000;
    printf("%llu ms\n", t);
}

void bubble_sort (int *a, int n) {
    int i, t, s = 1;
    while (s) {
        s = 0;
        for (i = 1; i < n; i++) {
            if (a[i] < a[i - 1]) {
                t = a[i];
                a[i] = a[i - 1];
                a[i - 1] = t;
                s = 1;
            }
        }
    }
}

void sort_array() {
    printf("Bubble sorting array of %d elements\n", ARRAY_LEN);
    int data[ARRAY_LEN], i;
    for(i=0; i<ARRAY_LEN; ++i){
        data[i] = rand();
    }
    bubble_sort(data, ARRAY_LEN);
}

int main(){
    start();
    sort_array();
    stop();
    return 0;
}
EOM

perf stat -e branch-misses,branch-misses,branch-misses,branch-misses,branches,branches,branches,branches ./sort
```

Returns very consistent results even when there are just 4 configurable counters available:

```
 Performance counter stats for './sort':

          28907769      branch-misses             #    1.00% of all branches          (49.99%)
          28899150      branch-misses             #    1.00% of all branches          (49.99%)
          28889166      branch-misses             #    1.00% of all branches          (50.01%)
          28891343      branch-misses             #    1.00% of all branches          (49.98%)
        2888662874      branches                                                      (50.01%)
        2889523912      branches                                                      (50.01%)
        2890523256      branches                                                      (49.99%)
        2890302010      branches                                                      (50.02%)

      27.091719217 seconds time elapsed

      13.523598000 seconds user
       0.012464000 seconds sys
```

## Unsupported perf use cases

- `perf record -b -e branch-misses -- ./sort` - PERF_SAMPLE_BRANCH_STACK not supported yet
- `perf test` fails in some test cases, but it does also on regular x86 machine

## Special raw events

List of all available event sources and their raw values can be found in `target/tachyum/pmu/events.h`. 
Special events group are used to trigger various modes of emulation:
  - special_event_1 (0xdd01, rdd01) - triggers cache-misses ratio from 1% to 10%
  - special_event_2 (0xdd02, rdd02) - does nothing, just increments itself by 10 every update cycle
  - special_event_3 (0xdd03, rdd03) - increments cpu_ticks by 1/4 of max counter value causing interrupt every fourth update cycle
  - special_event_4 (0xdd04, rdd04) - special event which counts the duration of performance testing in microseconds - used for verification if the counters are properly counting. It requires 5 second pause between test runs to reset the microsecond counter

This example shows how event **dd01** toggles the cache-missess ratio, request the event **dd00** to turn any special mode off

```
root@tachy:~# perf stat -e cache-references,cache-misses ./test

 Performance counter stats for './test':

            781000      cache-references
              7810      cache-misses              #    1.000 % of all cache refs

       3.034523265 seconds time elapsed

       2.425181000 seconds user
       0.025868000 seconds sys


root@tachy:~# perf stat -e rdd01,cache-references,cache-misses ./test

 Performance counter stats for './test':

              7790      rdd01
            779000      cache-references
             77900      cache-misses              #   10.000 % of all cache refs

       3.020892665 seconds time elapsed

       2.188899000 seconds user
       0.023442000 seconds sys


root@tachy:~# perf stat -e rdd00,cache-references,cache-misses ./test

 Performance counter stats for './test':

                 0      rdd00
            779000      cache-references
              7790      cache-misses              #    1.000 % of all cache refs

       3.022297365 seconds time elapsed

       2.147878000 seconds user
       0.022941000 seconds sys


root@tachy:~#
```

## PMU logging

- To enable PMU logging, use commandline switch `-d tachyum_pmu`
