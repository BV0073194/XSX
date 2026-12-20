.text
.globl probe
probe:
    movl (%rdi), %eax
    xorl %ebx, %eax
    movl %eax, 4(%rdi)
    outl %eax, $0xe9
    # Only the interactive and test hosts resume the VPs after all challenges.
    # Discover Microsoft Hv#1 via CPUID before using its read-only services.
    movl $1, %eax
    cpuid
    testl %ecx, %ecx
    jns unavailable
    movl $0x40000000, %eax
    cpuid
    cmpl $0x40000003, %eax
    jb unavailable
    movl $0x40000001, %eax
    cpuid
    cmpl $0x31237648, %eax
    jne unavailable
    movl $0x40000003, %eax
    cpuid
    andl $0x42, %eax              # AccessVpIndex and AccessPartitionReferenceCounter
    cmpl $0x42, %eax
    jne unavailable
    movl $0x40000002, %ecx        # HV_X64_MSR_VP_INDEX
    rdmsr
    movl %eax, %ebx
    movl $0x40000020, %ecx        # HV_X64_MSR_TIME_REF_COUNT, 100 ns ticks
    rdmsr
    movl %eax, 128(%rdi)          # Separate 64-bit slot per VP at VA 0x9080
    movl %edx, 132(%rdi)
    movl %ebx, %eax
    outl %eax, $0xeb
    jmp ready
unavailable:
    outl %eax, $0xec
    hlt
ready:
    # Only VP 0 resumes for input and display.
    testl %ebx, %ebx
    jnz parked
    movl $0x9040, %esi
next_sample:
    # Mailbox: request sequence, buttons, acknowledgement, previous buttons,
    # focused cell, enabled cell mask. No guest-supplied host addresses.
    movl 8(%rsi), %eax
    incl %eax
    cmpl (%rsi), %eax
    jne rejected
    movl 4(%rsi), %edx
    testl $0xffffcff0, %edx
    jnz rejected
    movl 12(%rsi), %eax
    movl %edx, 12(%rsi)
    notl %eax
    andl %eax, %edx

    # The guest handles rising edges. Left/right select column, up/down row.
    movl 16(%rsi), %ebx
    testl $4, %edx
    jz 1f
    andl $-2, %ebx
1:  testl $8, %edx
    jz 2f
    orl $1, %ebx
2:  testl $1, %edx
    jz 3f
    andl $-3, %ebx
3:  testl $2, %edx
    jz 4f
    orl $2, %ebx
4:  movl %ebx, 16(%rsi)
    testl $0x1000, %edx
    jz 5f
    btcl %ebx, 20(%rsi)
5:  testl $0x2000, %edx
    jz draw
    movl $0, 20(%rsi)

draw:
    # Fixed 128x72 RGBA surface, pitch 512. Draw four outlined switches.
    movl $0x10000, %edi
    movl $9216, %ecx
    movl $0xff21150c, %eax
    rep stosl
    xorl %r8d, %r8d
cell:
    movl %r8d, %edi
    andl $1, %edi
    shll $8, %edi
    addl $0x10610, %edi
    testl $2, %r8d
    jz 6f
    addl $18432, %edi
6:  movl $0xff513924, %r9d
    cmpl %ebx, %r8d
    jne 7f
    movl $0xffd8fac1, %r9d
7:  movl $0xff382716, %r10d
    btl %r8d, 20(%rsi)
    jnc 8f
    movl $0xff9cbb17, %r10d
8:  movl $30, %r11d
row:
    movl %r9d, %eax
    movl $56, %ecx
    rep stosl
    cmpl $28, %r11d
    ja border
    cmpl $2, %r11d
    jbe border
    subl $216, %edi
    movl %r10d, %eax
    movl $52, %ecx
    rep stosl
    addl $8, %edi
border:
    addl $288, %edi
    decl %r11d
    jnz row
    incl %r8d
    cmpl $4, %r8d
    jb cell
    # Timestamp only completed frames. A rejected request keeps the last time.
    movl $0x40000020, %ecx
    rdmsr
    movl %eax, 24(%rsi)
    movl %edx, 28(%rsi)
    movl (%rsi), %eax
    movl %eax, 8(%rsi)
    outl %eax, $0xea
    jmp next_sample
rejected:
    outl %eax, $0xef
    jmp next_sample
parked:
    hlt
