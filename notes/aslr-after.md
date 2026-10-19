# ASLR в xv6-riscv — заметки ПОСЛЕ реализации

## Что сделали (коротко)

Включили **рандомизацию при каждом `exec`**:

1. **`load_bias`** — сдвиг всех ELF-сегментов на случайное число страниц.
2. **`stack_gap`** — случайная дыра между концом образа и страницами стека.
3. **`RANDOMIZE_VA_SPACE`** в `kernel/param.h` — флаг вкл/выкл (как `randomize_va_space` в Linux).
4. Вспомогательные куски: RNG, релокация указателей в `.data`, `heapbase` для ленивых страниц.

---

## Изменённые файлы

| Файл | Зачем |
|------|--------|
| `kernel/param.h` | `RANDOMIZE_VA_SPACE`, лимиты страниц сдвига |
| `kernel/rand.c` | LCG, `rand_init`, `rand_below` |
| `kernel/exec.c` | Основная логика ASLR + `reloc_data` |
| `kernel/elf.h` | `elfshdr`, `elfsym` для релокации |
| `kernel/proc.h`, `proc.c` | Поле `heapbase` |
| `kernel/vm.c` | `vmfault` не заполняет «дыры» ниже кучи |
| `Makefile` | `rand.o`, `user/_aslrtest` |
| `user/aslrtest.c` | Демо разных адресов |
| `notes/aslr-before.md` | Разбор до кода |

---

## Как работает `exec` теперь

```text
load_bias = random * PGSIZE
для каждого ELF LOAD:
  va = ph.vaddr + load_bias
  uvmalloc(PGROUNDUP(va), va + memsz)   // без заливки дыры [0, va)
  loadseg(va)
  если сегмент writable → reloc_data()  // починить указатели в .data

stack_lo = PGROUNDUP(конец_образа) + random_gap
uvmalloc(stack_lo, stack_lo + (USERSTACK+1)*PGSIZE)
epc = elf.entry + load_bias
heapbase = sz   // куча только от конца стека вверх
```

### Почему нужна `reloc_data`

User-программы собраны **не PIE** (`user/user.ld` → база 0). В `.data` лежат **абсолютные** указатели на функции и строки (`quicktests[]` в `usertests`).

Если только сдвинуть сегменты, указатель `copyin` остаётся `0x4ac`, а код уже по `0x4ac + load_bias` → падение (мы видели `sepc=0x4ac`).

Релокация:

- читает **symtab** из ELF-файла;
- сдвигает слова, которые равны адресу **функции** (`STT_FUNC`);
- или попадают в **`.rodata`** (флаги секции: alloc, не write, не exec);
- особый случай `{0, "имя"}` когда функция лежит по адресу **0** (`copyinstr1`).

### Почему `heapbase`

`p->sz` после exec — верх стека (далеко в памяти). Диапазон `[0, sz)` включает **дыры** без PTE.

Ленивый `vmfault` раньше мог **создать страницу по адресу 0** при `read(fd, NULL, …)` — ломало тест `copyout`.  
Теперь: `vmfault` отказывает, если `va < p->heapbase` (начало кучи = конец стека после exec).

---

## Что НЕ трогали

- `TRAMPOLINE` / `TRAPFRAME` — как в `proc_pagetable()`.
- Ядерная таблица страниц.
- `user.ld` (линковка по-прежнему с 0; сдвиг только в ядре).

---

## Компромиссы и слабые места

| Тема | Реальность |
|------|------------|
| Энтропия | LCG + `ticks` ^ `pid` — для учебной ОС ок, не криптостойко |
| Релокация | Эвристика по symtab/rodata, не полный `rela.dyn` как у динамического линкера |
| PIE | В toolchain Docker `-pie` не поддержан — без релокации в ядре код бы не сдвинуть |
| Дыры | Между кодом и стеком остаются немапленные VA; `heapbase` защищает от ложного vmfault |
| Fork | Дочерний процесс наследует раскладку до следующего `exec` — нормально |

---

## Как проверять

### Сборка (Docker ITMO)

```bash
docker pull --platform linux/amd64 vityamand/xv6
docker run --platform linux/amd64 --rm -v "$PWD":/xv6 vityamand/xv6:latest bash -c 'cd /xv6 && make qemu'
```

### Быстрые тесты

```bash
python3 test-xv6.py -q usertests
```

Ожидание: `ALL TESTS PASSED` (проверено в Docker).

### Адреса меняются

В QEMU несколько раз (каждый раз новый процесс через `exec`):

```text
exec aslrtest
exec aslrtest
```

Программа `aslrtest` печатает `main=…` и `stack=…` — значения должны **отличаться** между запусками (редко могут совпасть случайно).

### Выключить ASLR

В `kernel/param.h` поставить `#define RANDOMIZE_VA_SPACE 0`, пересобрать — адреса снова стабильны как в vanilla xv6.

---

## Куда смотреть в коде

- Сдвиг и стек: `kernel/exec.c` → `kexec()`
- RNG: `kernel/rand.c`
- Лимиты: `kernel/param.h`
- Ленивая аллокация: `kernel/vm.c` → `vmfault()`
- Поле процесса: `kernel/proc.h` → `heapbase`

---

## Что можно улучшить дальше

- [ ] Парсить `.rela.dyn` / включить PIE, когда линкер позволит
- [ ] Рандомизировать **верх стека** ближе к `TRAPFRAME` (сложнее с `p->sz`)
- [ ] Сильнее RNG (hardware seed, если появится)
- [ ] Syscall `setrandomize` / per-process флаг
- [ ] Отдельный CI-тест на «два exec → разные адреса»

---

*Связанные заметки: [[aslr-before]]*
