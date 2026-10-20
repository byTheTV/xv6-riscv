#set document(
  title: "ЛР(aslr) P3319 Тарасов Владислав",
  author: "Тарасов Владислав Павлович",
)

#set page(
  paper: "a4",
  margin: (left: 3cm, right: 1.5cm, top: 2cm, bottom: 2cm),
  numbering: none,
)

#set text(
  font: "Liberation Serif",
  size: 14pt,
  lang: "ru",
  hyphenate: true,
)

#set par(
  justify: true,
  first-line-indent: (amount: 1.25cm, all: true),
  leading: 1.15em,
  spacing: 1.15em,
)

#set heading(numbering: "1.")
#show heading: it => {
  set text(font: "Liberation Serif", size: 14pt, weight: "bold")
  set par(first-line-indent: 0pt, justify: false)
  block(above: 1.4em, below: 0.8em, it)
}

#show figure: set par(first-line-indent: 0pt, hanging-indent: 0pt)
#show figure.caption: set text(size: 12pt)
#set figure(gap: 0.7em)
#show figure.where(kind: table): set figure.caption(position: top)

#show table: set text(size: 11pt)
#set table(
  stroke: 0.5pt + black,
  inset: (x: 6pt, y: 5pt),
  align: left + horizon,
)

#show raw.where(block: false): set text(font: "Liberation Mono", size: 11pt)
#show raw.where(block: true): set text(font: "Liberation Mono", size: 10pt)
#show link: underline

#let vgap = v(1fr)

// ---------------------------------------------------------------------------
// Титульный лист (как в образце ИТМО)
// ---------------------------------------------------------------------------
#align(center)[
  #set par(first-line-indent: 0pt, justify: false, leading: 0.95em)
  Федеральное государственное автономное образовательное учреждение \
  высшего образования \
  *«Национальный исследовательский университет ИТМО»*

  #v(0.9cm)
  Факультет Программной Инженерии и Компьютерной Техники
]

#vgap

#align(center)[
  #set par(first-line-indent: 0pt, justify: false, leading: 1.1em)
  Лабораторная работа \
  *«ASLR»*

  #v(0.45cm)
  по дисциплине «Операционные системы»
]

#vgap

#align(right)[
  #set par(first-line-indent: 0pt, justify: false, leading: 1.05em)
  #box[
    #set align(left)
    *Преподаватель:* \
    Бойко Владислав

    #v(0.45cm)
    *Выполнил:* \
    Тарасов Владислав Павлович \
    *Группа:* P3319
  ]
]

#vgap

#align(center)[
  #set par(first-line-indent: 0pt)
  Санкт-Петербург, 2026 г.
]

#pagebreak()

#set page(numbering: "1")
#counter(page).update(1)

#outline(title: "Содержание", indent: 1.2em)

#pagebreak()

= Цель работы

Реализовать рандомизацию пользовательского адресного пространства (ASLR) в xv6-riscv при загрузке программ, чтобы виртуальные адреса кода и стека не были константами для атакующего.

= Постановка задачи

В исходном xv6 ELF-образ процесса всегда отображается с виртуального адреса 0, стек располагается сразу после сегментов. Это позволяет заранее знать смещения функций и строить эксплойты с фиксированным адресом возврата (return-to-libc, ROP).

Требуется: при каждом `exec` случайно сдвигать загрузку образа и положение стека, не затрагивая служебные страницы ядра `TRAPFRAME` и `TRAMPOLINE`, и сохранить работоспособность системных тестов.

= Ход работы

Исходный код и история изменений: #link("https://github.com/byTheTV/xv6-riscv/tree/lab-aslr")[github.com/byTheTV/xv6-riscv, ветка `lab-aslr`].

== Карта памяти процесса

Верх адресного пространства фиксирован: вход и выход из ядра завязаны на константный VA `TRAPFRAME` в `trampoline.S`. Рандомизируется только нижняя часть карты.

#figure(
  table(
    columns: (1.4cm, 1fr, 1fr),
    align: (center, left, left),
    fill: (_, y) => if y == 0 { luma(230) } else { none },
    [*VA*], [*До ASLR*], [*После ASLR*],
    [верх], [TRAMPOLINE, TRAPFRAME], [без изменений],
    [], [куча (sbrk / vmfault)], [куча от heapbase вверх],
    [], [стек сразу после образа], [стек после случайного stack_gap],
    [], [text / data / bss с адреса 0], [образ по ph.vaddr + load_bias],
    [0], [нет дыры], [возможна дыра ниже образа],
  ),
  caption: [Пользовательское адресное пространство],
)

#figure(
  table(
    columns: (1fr, 1fr),
    align: center,
    fill: (x, y) => {
      if y == 0 { luma(230) }
      else if y == 1 { luma(236) }
      else if y == 2 { rgb("#d9ead3") }
      else if y == 3 { rgb("#cfe2f3") }
      else if y == 4 { luma(248) }
      else { rgb("#fff2cc") }
    },
    [*До (сверху вниз)*], [*После (сверху вниз)*],
    [TRAMPOLINE / TRAPFRAME --- фикс.], [TRAMPOLINE / TRAPFRAME --- фикс.],
    [куча], [куча от heapbase],
    [стек], [стек после stack_gap],
    [---], [дыра (stack_gap)],
    [text / data с VA = 0], [text / data + load_bias; ниже --- дыра],
  ),
  caption: [Схема раскладки VA. Служебные страницы ASLR не двигает.],
)

`fork` копирует текущую раскладку родителя. Новый случайный сдвиг выбирается только в `exec`.

== Реализация

Случайность задаётся при `kexec` (`kernel/exec.c`):

#figure(
  table(
    columns: (3.2cm, 1fr),
    [*Параметр*], [*Назначение*],
    [`load_bias`], [сдвиг ELF LOAD-сегментов, кратный странице; до 256 страниц],
    [`stack_gap`], [дыра между концом образа и стеком; до 512 страниц],
    [`epc`], [точка входа: `elf.entry + load_bias`],
    [`heapbase`], [граница, ниже которой lazy-`vmfault` не выделяет страницы],
  ),
  caption: [Что рандомизируется при `exec`],
)

Seed RNG: `ticks XOR (pid << 16) XOR` константа перемешивания `0x9e3779b97f4a7c15` (64-битная golden-ratio constant, как в hash-mix / SplitMix64). Генератор --- простой LCG (`kernel/rand.c`).

Пользовательские бинарники xv6 --- не PIE (линкер `user/user.ld` начинает образ с 0). Абсолютные указатели в `.data` после сдвига правятся функцией `reloc_data`: проход writable-сегмента, поиск адресов функций из ELF symtab и указателей в read-only секции, затем `+= load_bias`.

#figure(
  table(
    columns: (4.2cm, 1fr),
    [*Файл*], [*Роль*],
    [`kernel/exec.c`], [bias, gap, reloc, `epc`, `heapbase`],
    [`kernel/aslr.c`], [чтение `/rvspace`: символ `0` выключает ASLR],
    [`kernel/rand.c`], [LCG],
    [`kernel/vm.c`], [`vmfault` не заполняет дыры при `va < heapbase`],
    [`kernel/param.h`], [`RANDOMIZE_VA_SPACE`, лимиты сдвигов],
    [`user/aslrtest.c`], [печать адресов `main` и стека],
    [`user/victim.c`], [демо переполнения стека],
  ),
  caption: [Изменённые и добавленные файлы],
)

Имя файла `/rvspace` (не `randomize_va_space`) из-за ограничения `DIRSIZ = 14` в xv6.

== Демонстрация зависимости эксплойта от фиксированных адресов

Программа `victim` копирует файл `payload` в стековый буфер 48 байт через `memmove` без проверки длины (`strcpy` непригоден: в адресе есть байт `NUL`). Payload затирает saved return address адресом `win` из ELF (`nm`).

#figure(
  table(
    columns: (4.4cm, 1fr),
    [*Режим*], [*Ожидаемый результат*],
    [`echo 0 > rvspace`], [EXPLOIT OK: reached win() --- адрес win совпадает с payload],
    [`echo 1 > rvspace`], [тот же payload указывает на старый VA; EXPLOIT OK нет],
  ),
  caption: [Сценарий victim payload],
)

ASLR не устраняет переполнение буфера: он ломает эксплойт с заранее зашитым виртуальным адресом.

= Тестирование

#figure(
  table(
    columns: (5.3cm, 3.3cm, 1fr),
    [*Проверка*], [*Ожидание*], [*Зачем*],
    [usertests (test-xv6.py)], [все тесты пройдены], [регрессия после дыр в VA],
    [два запуска aslrtest, rvspace=1], [разные main и stack], [рандомизация при exec],
    [victim payload при 0 и 1], [успех / отказ], [фиксированный payload vs ASLR],
  ),
  caption: [План проверки],
)

Ограничения реализации, существенные для защиты: слабый RNG; эвристическая релокация вместо PIE/`rela.dyn`; нет KASLR; энтропия ограничена лимитами страниц.

= Заключение

ASLR внедрён в точке загрузки программ (`exec`): случайные `load_bias` и `stack_gap`, runtime-переключатель `/rvspace`, правка абсолютных указателей в `.data`, поле `heapbase` для совместимости с ленивой кучей. Служебные страницы trap/trampoline не сдвигаются. Демо `victim` показывает, что эксплойт с константным адресом работает без ASLR и перестаёт попадать в цель при включённой рандомизации.
