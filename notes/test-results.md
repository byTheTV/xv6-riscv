# Лог прогона тестов (ASLR)

Прогон в Docker-образе `vityamand/xv6:latest` (2026-10-19).

## Сборка

```bash
make -j$(nproc) fs.img kernel/kernel
```

Успешно (в т.ч. `victim`, `payload`, `rvspace` на fs).

## Регрессия

| Команда | Результат |
|---------|-----------|
| `python3 test-xv6.py -q usertests` | **ALL TESTS PASSED** |
| `python3 test-xv6.py usertests` (полный) | **ALL TESTS PASSED** |
| `python3 test-xv6.py lazytests` | **FAIL** (~10 мин): ждёт `ALL TESTS PASSED`, а в QEMU уходит `usertests lazytests` → `NO TESTS EXECUTED` |
| `python3 test-xv6.py cowtest` | То же (это не бинарь `cowtest`, а подстрока в имени теста usertests) |

`lazytests` / `cowtest` — отдельные программы в `fs.img`, их гоняют вручную в QEMU:

```bash
make qemu
# в shell xv6:
lazytests
cowtest
```

Прогон 2026-10-19 (Docker, после уборки комментариев): при `rvspace=1` — `lazytests` падает на `usertrap()`; `cowtest` — `fork() failed`. При `echo 0 > rvspace` — другие ошибки (`sbrk() failed` в lazy-тестах). Для сдачи по заданию ASLR обычно хватает **`usertests`** + `aslrtest` + демо `victim`; lazy/cow — отдельная линия (ленивая аллокация / COW), не обязательны в чеклисте ASLR.

## Демо ASLR / эксплойт

| Сценарий | Ожидание | Проверено |
|----------|----------|-----------|
| `echo 0 > rvspace` + `victim payload` | `EXPLOIT OK` | Да |
| `echo 1 > rvspace` + тот же `payload` | Нет `EXPLOIT OK` (fault или нормальный возврат) | Да (`usertrap` / неверный PC) |
| `exec aslrtest` дважды при `rvspace=1` | Разные `main`/`stack` | Вручную в QEMU |

## Runtime-флаг

Файл **`/rvspace`** на корневом разделе xv6 (имя укорочено: `DIRSIZ == 14` в `kernel/fs.h`).  
Первый символ `0` — ASLR выкл, иначе вкл. На хосте шаблон: файл `rvspace` в корне репозитория → попадает в `fs.img` при `make fs.img`.
