# ASLR в xv6-riscv — заметки ПОСЛЕ реализации

## Что сделали (коротко)

1. **`load_bias`** — сдвиг ELF-сегментов на случайное число страниц при `exec`.
2. **`stack_gap`** — случайная дыра между концом образа и стеком.
3. **`/rvspace`** на диске xv6 — runtime вкл/вык ASLR (`kernel/aslr.c`).
4. **`RANDOMIZE_VA_SPACE`** в `kernel/param.h` — compile-time master switch.
5. **`ASLR_DEBUG`** — опциональный `printk` в `exec` (по умолчанию `0`).
6. Вспомогательное: RNG, `reloc_data`, `heapbase`, `aslrtest`, демо **`victim`/`payload`**.

Связанные заметки: [[aslr-before]], [[exploit-demo]], [[aslr-report]], [[test-results]].

---

## Изменённые и новые файлы

| Файл | Зачем |
|------|--------|
| `kernel/exec.c` | ASLR в `kexec`, `reloc_data` |
| `kernel/aslr.c` | Чтение `/rvspace` |
| `kernel/rand.c` | LCG |
| `kernel/param.h` | Лимиты, `ASLR_DEBUG` |
| `kernel/proc.h`, `proc.c`, `vm.c` | `heapbase`, `vmfault` |
| `kernel/elf.h` | Секции/symtab для релокации |
| `user/aslrtest.c` | Печать адресов |
| `user/victim.c`, `user/victim_stub.c` | Демо overflow |
| `scripts/gen-payload.*` | Сборка `payload` на хосте |
| `rvspace` | Шаблон флага (в `fs.img`) |
| `notes/*` | Документация и отчёт |

---

## Как работает `exec`

```text
aslr_refresh()   // перечитать /rvspace
если aslr_active():
  load_bias, stack_gap = random * PGSIZE
для каждого ELF LOAD:
  va = ph.vaddr + load_bias
  uvmalloc(PGROUNDUP(va), va + memsz)
  loadseg(va); reloc_data() для writable сегментов
stack_lo = PGROUNDUP(конец образа) + stack_gap
epc = elf.entry + load_bias
heapbase = sz
```

### `reloc_data`

Не-PIE бинарники хранят абсолютные указатели в `.data`. Релокация по **symtab** (функции) и **rodata** + случай `{0, str}` для функции по адресу 0.

### `heapbase`

`p->sz` покрывает дыры в VA; без `heapbase` ленивый `vmfault` мог бы отмапить страницу по `NULL` (тест `copyout`).

---

## Runtime: `/rvspace`

Аналог Linux `randomize_va_space`, но имя **`rvspace`** — в xv6 имя файла в каталоге ≤ 14 символов (`DIRSIZ`).

```text
$ echo 0 > rvspace    # фиксированные адреса (как vanilla)
$ echo 1 > rvspace    # ASLR при каждом exec
```

Compile-time: `#define RANDOMIZE_VA_SPACE 0` в `param.h` — отключает ASLR полностью.

Отладка: `#define ASLR_DEBUG 1` — строка `exec name: aslr=… load_bias=… stack_lo=…`.

---

## Демо эксплойта

См. [[exploit-demo]]: `victim payload` при `rvspace=0` vs `1`.

---

## Что НЕ входит в эту ЛР (другие задания курса)

- `vmprint` — лаба **pteprint**
- Lazy `sbrk` целиком — **lazyalloc** (мы только совместимость)
- COW fork — **cow**
- Swap, huge pages, shmem, NIC и т.д.

---

## Защита: шпаргалка (раздел C)

### Карта памяти

- **Верх фиксирован:** `TRAPFRAME`, `TRAMPOLINE`.
- **Рандомизируем:** база ELF + зазор до стека.
- **Куча** растёт от `heapbase` (= конец стека после `exec`) вверх к `TRAPFRAME`.

### `fork` vs `exec`

- **`fork`** — копия адресного пространства родителя (ASLR не пересчитывается).
- **`exec`** — новая раскладка, новый `load_bias` / `stack_gap`.

### Ограничения

- Слабый RNG; мало бит энтропии в пределах `ASLR_*_MAX_PAGES`.
- Релокация эвристическая, не dynamic linker.
- Нет KASLR / ASLR для `mmap`.

---

## Как проверять

```bash
# Docker ITMO
make fs.img && make qemu

python3 test-xv6.py -q usertests
exec aslrtest
echo 0 > rvspace && victim payload
echo 1 > rvspace && victim payload
```

Актуальный лог: [[test-results]].

---

## Отчёт для Moodle

Шаблон: [[aslr-report]] — перенеси в PDF по правилам os-course.

---

## Возможные улучшения (не обязательны)

- [ ] Syscall вместо файла `/rvspace`
- [ ] Полные ELF relocations / PIE
- [ ] Больше энтропии в RNG
