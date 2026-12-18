.text
.globl probe
probe:
    movl (%rdi), %eax
    xorl %ebx, %eax
    movl %eax, 4(%rdi)
    outl %eax, $0xe9
    hlt
