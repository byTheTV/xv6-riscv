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
| `python3 test-xv6.py lazytests` | Таймаут / не завершён в фоне (перезапусти локально) |
| `python3 test-xv6.py cowtest` | Не дождались в том же прогоне |

Рекомендация перед сдачей:

```bash
python3 test-xv6.py lazytests
python3 test-xv6.py cowtest
```

## Демо ASLR / эксплойт

| Сценарий | Ожидание | Проверено |
|----------|----------|-----------|
| `echo 0 > rvspace` + `victim payload` | `EXPLOIT OK` | Да |
| `echo 1 > rvspace` + тот же `payload` | Нет `EXPLOIT OK` (fault или нормальный возврат) | Да (`usertrap` / неверный PC) |
| `exec aslrtest` дважды при `rvspace=1` | Разные `main`/`stack` | Вручную в QEMU |

## Runtime-флаг

Файл **`/rvspace`** на корневом разделе xv6 (имя укорочено: `DIRSIZ == 14` в `kernel/fs.h`).  
Первый символ `0` — ASLR выкл, иначе вкл. На хосте шаблон: файл `rvspace` в корне репозитория → попадает в `fs.img` при `make fs.img`.
