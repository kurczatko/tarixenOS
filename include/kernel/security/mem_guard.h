#ifndef KERNEL_SECURITY_MEM_GUARD_H
#define KERNEL_SECURITY_MEM_GUARD_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Inicjalizuje strazniki pamieci na starcie jadra: weryfikuje granice sekcji,
 * czystosc wyzerowanego .bss, kanarki w .data/.bss/stosie oraz sume kontrolna
 * sekcji .text i .rodata. W razie wykrycia nadpisania wywoluje panika().
 */
void mem_guard_init(void);

/**
 * Sprawdza spójnosc straznikow pamieci oraz sumy kontrolnej .text/.rodata.
 * W razie wykrycia uszkodzenia wywoluje panika("wykryto uszkodzenie pamieci").
 */
void mem_guard_check(void);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_SECURITY_MEM_GUARD_H */
