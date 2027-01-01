<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE TS>
<TS version="2.1" language="ru_RU">
<context>
    <name></name>
    <!-- Device log frame-trace columns (modules/watch). -->
    <message>
        <source>Type ID</source>
        <translation>Тип</translation>
    </message>
    <message>
        <source>Cause</source>
        <translation>Причина</translation>
    </message>
    <message>
        <source>IOA</source>
        <!-- Short on purpose: it is a column header beside Тип and Причина,
             where "Адрес" is unambiguous, and the full "Адрес объекта" clips. -->
        <translation>Адрес</translation>
    </message>
    <!-- Manual-review fixes, 2026-10-24 (backlog 875, 871, 891, 877, 924,
         916). -->
    <message>
        <source>Time (interval start)</source>
        <translation>Время (начало интервала)</translation>
    </message>
    <message>
        <source>Period: {} – {}</source>
        <translation>Период: {} – {}</translation>
    </message>
    <message>
        <source>Printed: {}</source>
        <translation>Напечатано: {}</translation>
    </message>
    <message>
        <source>The summary is limited to {} rows and ends at {}.</source>
        <translation>Сводка ограничена {} строками и заканчивается в {}.</translation>
    </message>
    <message>
        <source>The summary is limited to {} columns; {} items were not added.</source>
        <translation>Сводка ограничена {} столбцами; не добавлено элементов: {}.</translation>
    </message>
    <message>
        <source>New Folder</source>
        <translation>Новая папка</translation>
    </message>
    <message>
        <source>Announce a new alarm aloud. Drawn disabled where this computer has no voice.</source>
        <translation>Объявлять новую тревогу голосом. Недоступно, если на этом компьютере нет синтезатора речи.</translation>
    </message>
    <message>
        <source>Delete the page &quot;{}&quot;? Its windows can be reopened from the trash.</source>
        <translation>Удалить страницу «{}»? Её окна можно будет открыть снова из корзины.</translation>
    </message>
    <message>
        <source>Delete Page</source>
        <translation>Удаление страницы</translation>
    </message>
    <!-- portfolio/portfolio_delete.cpp -->
    <message>
        <source>Remove &quot;{}&quot; from the portfolio &quot;{}&quot;?</source>
        <translation>Убрать «{}» из портфолио «{}»?</translation>
    </message>
    <message>
        <source>Delete the portfolio &quot;{}&quot; with its list of objects? This cannot be undone.</source>
        <translation>Удалить портфолио «{}» вместе со списком объектов? Отменить удаление нельзя.</translation>
    </message>
    <message>
        <source>Remove from Portfolio</source>
        <translation>Удаление из портфолио</translation>
    </message>
    <message>
        <source>Delete Portfolio</source>
        <translation>Удаление портфолио</translation>
    </message>
    <!-- bulk_create/qt/bulk_create_preview_panel.cpp -->
    <message>
        <source>Assigned by the Server</source>
        <translation>Назначает Сервер</translation>
    </message>
    <message>
        <source>Disable &quot;{}&quot;? Its data stops updating and control through it is refused until it is enabled again.</source>
        <translation>Отключить «{}»? Его данные перестанут обновляться, а управление через него будет запрещено, пока его снова не включат.</translation>
    </message>
    <message>
        <source>Device (backup)</source>
        <translation>Устройство (резерв)</translation>
    </message>
    <message>
        <source>Channel (backup)</source>
        <translation>Канал (резерв)</translation>
    </message>
    <message>
        <source>Device (control)</source>
        <translation>Устройство (управление)</translation>
    </message>
    <message>
        <source>Channel (control)</source>
        <translation>Канал (управление)</translation>
    </message>
    <!-- Device log filter bar (modules/watch). "I-format" / "S/U-format" are
         the IEC 60870-5-104 §5.1 APCI format names and stay as-is. -->
    <message>
        <source>All frames</source>
        <translation>Все кадры</translation>
    </message>
    <message>
        <source>I-format</source>
        <translation>Формат I</translation>
    </message>
    <message>
        <source>S/U-format</source>
        <translation>Формат S/U</translation>
    </message>
    <message>
        <source>Errors only</source>
        <translation>Только ошибки</translation>
    </message>
    <message>
        <source>Filter by IOA, type or cause</source>
        <translation>Фильтр по адресу, типу или причине</translation>
    </message>
    <!-- Table view: what a row is bound to — a NodeId, or the expression for
         a computed row (modules/table). -->
    <message>
        <source>Source</source>
        <translation>Источник</translation>
    </message>
    <!-- Status strip: an armed frame capture (main_window/status_bar). -->
    <message>
        <source>Capturing</source>
        <translation>Идёт захват</translation>
    </message>
    <!-- Status strip: the ping cell when the round trip crosses the stall
         threshold, and the local events that announce the stall and its end
         (main_window/status_bar/session_status_provider.cpp). -->
    <message>
        <source>no response</source>
        <translation>нет ответа</translation>
    </message>
    <message>
        <source>The server has not answered a ping for </source>
        <translation>Сервер не отвечает на опрос уже </translation>
    </message>
    <message>
        <source> ms. Either the connection is degraded, or the client itself has stopped running: the operating system can suspend a client whose window is not visible, which halts data and events, not only the display.</source>
        <translation> мс. Либо ухудшилось соединение, либо остановился сам клиент: операционная система может приостановить клиент, окно которого не видно, и тогда прекращается приём данных и событий, а не только обновление экрана.</translation>
    </message>
    <message>
        <source>The server is answering again.</source>
        <translation>Сервер снова отвечает.</translation>
    </message>
    <!-- APCI columns (IEC 60870-5-104 §5.1). N(S)/N(R) is the standard's own
         notation for the send/receive sequence numbers and is not translated,
         like RX/TX below. -->
    <message>
        <source>Fmt</source>
        <translation>Форм.</translation>
    </message>
    <message>
        <source>N(S)/N(R)</source>
        <translation>N(S)/N(R)</translation>
    </message>
    <!-- Device log frame-trace mode (modules/watch). RX/TX are the
         protocol-standard direction abbreviations and are kept as-is
         in Russian, matching the drivers' own #RX:/$TX: markers. -->
    <message>
        <source>Frame trace</source>
        <translation>Трассировка кадров</translation>
    </message>
    <message>
        <source>Dir</source>
        <translation>Напр.</translation>
    </message>
    <message>
        <source>RX</source>
        <translation>RX</translation>
    </message>
    <message>
        <source>TX</source>
        <translation>TX</translation>
    </message>
    <!-- Frame-decode pane (modules/watch). APCI, ASDU and the type/cause
         mnemonics are the standard's own notation and stay as they are; the
         field labels around them are ordinary UI text. -->
    <message>
        <source>APCI</source>
        <translation>APCI</translation>
    </message>
    <message>
        <source>ASDU</source>
        <translation>ASDU</translation>
    </message>
    <message>
        <source>Start</source>
        <translation>Начало</translation>
    </message>
    <message>
        <source>APDU length</source>
        <translation>Длина APDU</translation>
    </message>
    <message>
        <source>N(S) send</source>
        <translation>N(S) передача</translation>
    </message>
    <message>
        <source>N(R) recv</source>
        <translation>N(R) приём</translation>
    </message>
    <message>
        <source>S-format</source>
        <translation>Формат S</translation>
    </message>
    <message>
        <source>U-format</source>
        <translation>Формат U</translation>
    </message>
    <message>
        <source>SQ / count</source>
        <translation>SQ / кол-во</translation>
    </message>
    <message>
        <source>Cause (COT)</source>
        <translation>Причина (COT)</translation>
    </message>
    <message>
        <source>Originator</source>
        <translation>Инициатор</translation>
    </message>
    <message>
        <source>Common address</source>
        <translation>Общий адрес</translation>
    </message>
    <message>
        <source>Information objects</source>
        <translation>Объекты информации</translation>
    </message>
    <message>
        <source>Command</source>
        <translation>Команда</translation>
    </message>
    <message>
        <source>Qualifier</source>
        <translation>Квалификатор</translation>
    </message>
    <message>
        <source>Sequence</source>
        <translation>Последовательность</translation>
    </message>
    <message>
        <source>Field</source>
        <translation>Поле</translation>
    </message>
    <message>
        <source>Offset</source>
        <translation>Смещение</translation>
    </message>
    <message>
        <source>bytes</source>
        <translation>байт</translation>
    </message>
    <message>
        <source>Mapped node</source>
        <translation>Привязка</translation>
    </message>
    <message>
        <source>Not in the device&apos;s address map</source>
        <translation>Нет в карте адресов устройства</translation>
    </message>
    <message>
        <source>No frame selected</source>
        <translation>Кадр не выбран</translation>
    </message>
    <message>
        <source>No octets were captured for this line.</source>
        <translation>Для этой строки октеты не записаны.</translation>
    </message>
    <message>
        <source>Not an IEC 60870-5-104 APDU.</source>
        <translation>Не APDU МЭК 60870-5-104.</translation>
    </message>
    <!-- File-store message-box titles (modules/filesystem). -->
    <message>
        <source>Open File</source>
        <translation>Открыть файл</translation>
    </message>
    <message>
        <source>Add File</source>
        <translation>Добавить файл</translation>
    </message>
    <!-- Export/import and resource-error messages. All reach the operator
         through RunMessageBox (ResourceError text via ShowResourceError).
         Translate() looks up the empty context and lupdate never sees it. -->
    <message>
        <source>Error</source>
        <translation>Ошибка</translation>
    </message>
    <message>
        <source>No item</source>
        <translation>Нет элемента</translation>
    </message>
    <message>
        <source>Export failed. Please check that Microsoft Excel is installed correctly.</source>
        <translation>Не удалось выполнить экспорт. Проверьте, что Microsoft Excel установлен корректно.</translation>
    </message>
    <!-- modules/write/write_model.cpp — the control-command review an
         operator answers before an irreversible field action
         (docs/client/ux/principles.md §7, backlog 1118), and the Control
         dialog's condition row. Goes through Translate(), so it lives in
         the empty context and lupdate never sees it. The review's row
         labels are ControlReviewDialog's own. -->
    <message>
        <source>One stage: the command goes to the device as soon as you send it.</source>
        <translation>Один этап: команда уходит на устройство сразу после отправки.</translation>
    </message>
    <message>
        <source>Stage 2 of 2: the command goes to the device as soon as you send it.</source>
        <translation>Этап 2 из 2: команда уходит на устройство сразу после отправки.</translation>
    </message>
    <message>
        <source>Stage 2 of 2: the device has accepted the selection and is waiting for the command.</source>
        <translation>Этап 2 из 2: устройство приняло выбор и ожидает команду.</translation>
    </message>
    <message>
        <source>This control command is sent to physical equipment and cannot be undone remotely.</source>
        <translation>Эта команда управления передаётся на оборудование и не может быть отменена дистанционно.</translation>
    </message>
    <message>
        <source>anonymous</source>
        <translation>анонимно</translation>
    </message>
    <message>
        <source>Satisfied</source>
        <translation>Выполнено</translation>
    </message>
    <message>
        <source>Required:</source>
        <translation>Требуется:</translation>
    </message>
    <message>
        <source>now:</source>
        <translation>сейчас:</translation>
    </message>
    <message>
        <source>Cannot be evaluated:</source>
        <translation>Не определено:</translation>
    </message>
    <!-- modules/write/control_confirmation.cpp — the disabled reason of
         «Подтверждение управления» for an account without the Configure
         right (backlog 1118). -->
    <message>
        <source>Only an administrator can switch control confirmation off.</source>
        <translation>Отключить подтверждение управления может только администратор.</translation>
    </message>
    <message>
        <source>Search tags, objects, commands…</source>
        <translation>Поиск объектов, сигналов, команд…</translation>
    </message>
    <!-- common/common/format.h's fallback labels, worded in
         client/services/core_ui_text.cpp (FallbackLabelText): the fallback
         state labels for a two-state item without its own TsFormat labels, and
         the placeholder for an unresolvable display name. -->
    <message>
        <source>On</source>
        <translation>Вкл</translation>
    </message>
    <message>
        <source>Off</source>
        <translation>Откл</translation>
    </message>
    <message>
        <source>#NAME?</source>
        <translation>#ИМЯ?</translation>
    </message>
    <!-- main_window/activity_bar section labels + overview_page.cpp -->
    <message>
        <source>Overview</source>
        <translation>Обзор</translation>
    </message>
    <message>
        <source>Alarms</source>
        <translation>Тревоги</translation>
    </message>
    <message>
        <source>Active power</source>
        <translation>Активная мощность</translation>
    </message>
    <message>
        <source>Trends</source>
        <translation>Тренды</translation>
    </message>
    <message>
        <source>Voltages</source>
        <translation>Напряжения</translation>
    </message>
    <message>
        <source>Substations</source>
        <translation>Подстанции</translation>
    </message>
    <message>
        <source>Tables</source>
        <translation>Таблицы</translation>
    </message>
    <message>
        <source>Administration</source>
        <translation>Администрирование</translation>
    </message>
    <!-- main_window/command_palette_qt.cpp + tag search -->
    <message>
        <source>Type a command…</source>
        <translation>Введите команду…</translation>
    </message>
    <!-- main_window/main_window_qt.cpp (the context bar's escalation ladder:
         the annunciator chip and the alarm-flood pill). The annunciator names
         the condition and not the count, because the `Критично N` tile states
         the count right beside it. -->
    <message>
        <source>Unacknowledged critical</source>
        <translation>Неквитированная критичная</translation>
    </message>
    <message>
        <source>Alarm flood</source>
        <translation>Поток тревог</translation>
    </message>
    <!-- modules/graph series inspector + limit markers (2.4 trend workspace) -->
    <!-- modules/graph/metrix_graph.cpp: the trend legend's value grid. The
         column headers are painted from kThemedColumns and looked up per
         paint, so a language switch re-renders them. `Average` is not here:
         it reuses the summary view's own «Среднее» below, which is the same
         meaning. `Current` was freed for this column by giving the events
         period filter the source `Current events` (task 418). Kept short:
         the numeric cells are 68 px and drawText does not elide. -->
    <message>
        <source>Current</source>
        <translation>Текущее</translation>
    </message>
    <message>
        <source>Min</source>
        <translation>Мин</translation>
    </message>
    <message>
        <source>Max</source>
        <translation>Макс</translation>
    </message>
    <message>
        <source>@ cursor</source>
        <translation>Курсор</translation>
    </message>
    <message>
        <source>Series</source>
        <translation>Серия</translation>
    </message>
    <message>
        <source>Current colour</source>
        <translation>Текущий цвет</translation>
    </message>
    <message>
        <source>Info</source>
        <translation>Информация</translation>
    </message>
    <message>
        <source>Loading…</source>
        <translation>Загрузка…</translation>
    </message>
    <message>
        <source>NodeId</source>
        <translation>Идентификатор узла</translation>
    </message>
    <message>
        <source>Colour</source>
        <translation>Цвет</translation>
    </message>
    <message>
        <source>Appearance</source>
        <translation>Вид</translation>
    </message>
    <message>
        <source>Own pane</source>
        <translation>Отдельная область</translation>
    </message>
    <message>
        <source>Show dots</source>
        <translation>Показывать точки</translation>
    </message>
    <message>
        <source>Stepped</source>
        <translation>Ступенчато</translation>
    </message>
    <message>
        <source>Y-axis</source>
        <translation>Ось Y</translation>
    </message>
    <message>
        <source>Auto</source>
        <translation>Авто</translation>
    </message>
    <message>
        <source>Limits &amp; annotations</source>
        <translation>Уставки и аннотации</translation>
    </message>
    <message>
        <source>No limits configured</source>
        <translation>Уставки не заданы</translation>
    </message>
    <message>
        <source>Node</source>
        <translation>Узел</translation>
    </message>
    <message>
        <source>Alarm low</source>
        <translation>Аварийная нижняя</translation>
    </message>
    <message>
        <source>Warning low</source>
        <translation>Предупредительная нижняя</translation>
    </message>
    <message>
        <source>Warning high</source>
        <translation>Предупредительная верхняя</translation>
    </message>
    <message>
        <source>Alarm high</source>
        <translation>Аварийная верхняя</translation>
    </message>
    <!-- main_window/main_window_qt.cpp (Settings menu) -->
    <message>
        <source>Settings</source>
        <translation>Настройки</translation>
    </message>
    <!-- main_window/main_window_qt.cpp: the activity rail's own name, which is
         the label QMainWindow shows for it in the show/hide toolbars context
         menu. Matches the published manual, which calls the rail
         «Панель разделов» (scada-docs/client/workbench.md, anchor
         #activity-bar) rather than a literal rendering of "activity bar". -->
    <message>
        <source>Activity bar</source>
        <translation>Панель разделов</translation>
    </message>
    <!-- main_window/main_window_qt.cpp + pages/page_commands.cpp: the activity
         rail's page context menu. "Open page", "Move up"/"Move down" and
         "Delete page" are rail-only; "Duplicate" is also a Page-menu command. -->
    <message>
        <source>Open page</source>
        <translation>Открыть страницу</translation>
    </message>
    <message>
        <source>Duplicate</source>
        <translation>Дублировать</translation>
    </message>
    <message>
        <source>Move up</source>
        <translation>Переместить вверх</translation>
    </message>
    <message>
        <source>Move down</source>
        <translation>Переместить вниз</translation>
    </message>
    <message>
        <source>Delete page</source>
        <translation>Удалить страницу</translation>
    </message>
    <!-- Suffix appended to a duplicated page's title: "Обзор — копия". -->
    <message>
        <source>copy</source>
        <translation>копия</translation>
    </message>
    <!-- main_window/main_menu/main_menu_model.cpp: the single Settings menu
         item that opens the preferences dialog (SettingsDialog). The ellipsis
         is the platform convention for "this opens a dialog" and is kept in
         the translation. -->
    <message>
        <source>Settings...</source>
        <translation>Настройки...</translation>
    </message>
    <!-- main_window/main_menu/main_menu_model.cpp: Settings -> Colour scheme,
         the experimental UX design-token themes. Deliberately not "Appearance",
         which Translate() already maps to "Вид" for the series inspector. -->
    <message>
        <source>Colour scheme</source>
        <translation>Цветовая схема</translation>
    </message>
    <!-- main_window/main_window_module.cpp: Settings -> Language. Both entries
         were missing entirely, so a Russian client listed its own languages as
         "English" and "Russian" - the settings dialog rendered "Язык: Russian"
         beside a form of Russian labels. Named in Russian rather than as
         autonyms ("English"/"Русский") to match every other row of the dialog,
         which is translated rather than shown in its own locale. -->
    <message>
        <source>English</source>
        <translation>Английский</translation>
    </message>
    <message>
        <source>Russian</source>
        <translation>Русский</translation>
    </message>
    <message>
        <source>Follow system</source>
        <translation>Как в системе</translation>
    </message>
    <message>
        <source>Dark</source>
        <translation>Тёмное</translation>
    </message>
    <message>
        <source>Light</source>
        <translation>Светлое</translation>
    </message>
    <message>
        <source>High contrast</source>
        <translation>Высокая контрастность</translation>
    </message>
    <!-- main_window/status_bar/event_status_provider.cpp
         + modules/events/qt/severity_tile_strip.cpp (KPI severity tiles) -->
    <message>
        <source>Critical</source>
        <translation>Критично</translation>
    </message>
    <message>
        <source>Warning</source>
        <translation>Предупреждение</translation>
    </message>
    <message>
        <source>Unacknowledged</source>
        <translation>Не квитировано</translation>
    </message>
    <!-- modules/login/login_controller.cpp (security_mode_list) -->
    <message>
        <source>No security</source>
        <translation>Нет безопасности</translation>
    </message>
    <message>
        <source>Most secure available</source>
        <translation>Максимальная безопасность</translation>
    </message>
    <message>
        <source>Sign and encrypt</source>
        <translation>Подпись и шифрование</translation>
    </message>
    <!-- services/connection_manager.h: the Connections dialog, its password prompt and the status bar's server count -->
    <message>
        <source>Connections...</source>
        <translation>Подключения...</translation>
    </message>
    <message>
        <source>Connections</source>
        <translation>Подключения</translation>
    </message>
    <message>
        <source>Servers to connect to besides the one you sign in to. Each appears as a root in the Nodes pane once it is connected.</source>
        <translation>Серверы, к которым Клиент подключается помимо того, к которому выполнен вход. Каждый из них появляется отдельным корнем в панели «Узлы», когда подключится.</translation>
    </message>
    <message>
        <source>Server URI</source>
        <translation>URI сервера</translation>
    </message>
    <message>
        <source>Endpoint</source>
        <translation>Адрес</translation>
    </message>
    <message>
        <source>Security</source>
        <translation>Безопасность</translation>
    </message>
    <message>
        <source>Add</source>
        <translation>Добавить</translation>
    </message>
    <message>
        <source>Remove</source>
        <translation>Удалить</translation>
    </message>
    <message>
        <source>Every connection needs an endpoint and a server URI.</source>
        <translation>У каждого подключения должны быть адрес и URI сервера.</translation>
    </message>
    <message>
        <source>Two connections have the server URI {}.</source>
        <translation>URI сервера {} задан у двух подключений.</translation>
    </message>
    <message>
        <source>Export...</source>
        <translation>Экспорт...</translation>
    </message>
    <message>
        <source>Import...</source>
        <translation>Импорт...</translation>
    </message>
    <message>
        <source>Export Connections</source>
        <translation>Экспорт подключений</translation>
    </message>
    <message>
        <source>Import Connections</source>
        <translation>Импорт подключений</translation>
    </message>
    <message>
        <source>Connection lists (*.json)</source>
        <translation>Списки подключений (*.json)</translation>
    </message>
    <message>
        <source>Cannot write {}.</source>
        <translation>Не удалось записать {}.</translation>
    </message>
    <message>
        <source>{} is not a list of connections.</source>
        <translation>{} не является списком подключений.</translation>
    </message>
    <message>
        <source>Password for {} on {}:</source>
        <translation>Пароль пользователя {} на сервере {}:</translation>
    </message>
    <message>
        <source>Connect to Server</source>
        <translation>Подключение к серверу</translation>
    </message>
    <message>
        <source>{}, {} of {} servers</source>
        <translation>{}, серверов: {} из {}</translation>
    </message>
    <!-- modules/events/event_table_model.cpp (journal alarm surface) -->
    <message>
        <source>— pending —</source>
        <translation>— ожидает —</translation>
    </message>
    <!-- modules/table (reshell quality marks) -->
    <message>
        <source>Quality</source>
        <translation>Достоверность</translation>
    </message>
    <!-- modules/table, modules/timed_data: grid column headers. These used to
         be raw u"..." literals in app/string_const.h that never reached the
         Translate() seam. -->
    <message>
        <source>Source Timestamp</source>
        <translation>Метка времени источника</translation>
    </message>
    <message>
        <source>Server Timestamp</source>
        <translation>Метка времени сервера</translation>
    </message>
    <!-- modules/inspector: the quality pill's third band, for a signal whose
         value has never been delivered. Shared with modules/user_access, whose
         role pill uses it for a user whose AccessRights could not be read. -->
    <message>
        <source>No data</source>
        <translation>Нет данных</translation>
    </message>
    <!-- modules/inspector: the out-of-limit badge under the readout (1116).
         Hi/Lo are the warning limits, HiHi/LoLo the alarm ones. -->
    <message>
        <source>just now</source>
        <translation>только что</translation>
    </message>
    <message>
        <source>%1 min ago</source>
        <translation>%1 мин назад</translation>
    </message>
    <message>
        <source>%1 h ago</source>
        <translation>%1 ч назад</translation>
    </message>
    <message>
        <source>%1 d ago</source>
        <translation>%1 дн. назад</translation>
    </message>
    <message>
        <source>Trend, last hour</source>
        <translation>Тренд за последний час</translation>
    </message>
    <message>
        <source>Commands</source>
        <translation>Команды</translation>
    </message>
    <message>
        <source>Signals</source>
        <translation>Сигналы</translation>
    </message>
    <message>
        <source>A limit is not a number.</source>
        <translation>Уставка задана не числом.</translation>
    </message>
    <message>
        <source>All events</source>
        <translation>Все события</translation>
    </message>
    <message>
        <source>This view's events</source>
        <translation>События этого окна</translation>
    </message>
    <message>
        <source>Events: this view</source>
        <translation>События: это окно</translation>
    </message>
    <message>
        <source>%1 objects selected</source>
        <translation>Выбрано объектов: %1</translation>
    </message>
    <message>
        <source>…and %1 more</source>
        <translation>…и ещё %1</translation>
    </message>
    <message>
        <source>Above limit</source>
        <translation>Выше уставки</translation>
    </message>
    <message>
        <source>Below limit</source>
        <translation>Ниже уставки</translation>
    </message>
    <message>
        <source>Above alarm limit</source>
        <translation>Выше аварийной уставки</translation>
    </message>
    <message>
        <source>Below alarm limit</source>
        <translation>Ниже аварийной уставки</translation>
    </message>
    <!-- main_menu / modules/modus: Settings-menu entries. -->
    <message>
        <source>Language</source>
        <translation>Язык</translation>
    </message>
    <message>
        <source>Show Modus topology</source>
        <translation>Показывать топологию Modus</translation>
    </message>
    <message>
        <source>Use Modus runtime renderer</source>
        <translation>Использовать модуль отображения Modus</translation>
    </message>
    <!-- modules/display_view: operator-facing display document errors. -->
    <message>
        <source>No display document is assigned to this window.</source>
        <translation>Для этого окна не задана мнемосхема.</translation>
    </message>
    <message>
        <source>No display is loaded.</source>
        <translation>Мнемосхема не загружена.</translation>
    </message>
    <message>
        <source>Cannot open document</source>
        <translation>Не удалось открыть документ</translation>
    </message>
    <message>
        <source>Cannot render document</source>
        <translation>Не удалось отобразить документ</translation>
    </message>
    <message>
        <source>Cannot render document: invalid size.</source>
        <translation>Не удалось отобразить документ: неверный размер.</translation>
    </message>
    <message>
        <source>No display runtime is installed.</source>
        <translation>Модуль отображения мнемосхем не установлен.</translation>
    </message>
    <message>
        <source>Not enough memory to draw this display.</source>
        <translation>Недостаточно памяти для отображения мнемосхемы.</translation>
    </message>
    <message>
        <source>Good</source>
        <translation>Достоверно</translation>
    </message>
    <message>
        <source>Uncertain</source>
        <translation>Неопределённо</translation>
    </message>
    <message>
        <source>Bad</source>
        <translation>Недостоверно</translation>
    </message>
    <!-- modules/events/event_table_model.cpp -->
    <message>
        <source>Local Event</source>
        <translation>Локальное событие</translation>
    </message>
    <!-- main_window/status_bar/user_status_provider.cpp -->
    <message>
        <source>Administrator</source>
        <translation>Администратор</translation>
    </message>
    <message>
        <source>Operator</source>
        <translation>Оператор</translation>
    </message>
    <message>
        <source>Observer</source>
        <translation>Наблюдатель</translation>
    </message>
    <!-- modules/user_access/role_membership.cpp: well-known Role labels -->
    <message>
        <source>Anonymous</source>
        <translation>Анонимный</translation>
    </message>
    <message>
        <source>Authenticated user</source>
        <translation>Пользователь</translation>
    </message>
    <message>
        <source>Engineer</source>
        <translation>Инженер</translation>
    </message>
    <message>
        <source>Supervisor</source>
        <translation>Руководитель</translation>
    </message>
    <message>
        <source>Configuration administrator</source>
        <translation>Администратор конфигурации</translation>
    </message>
    <message>
        <source>Security administrator</source>
        <translation>Администратор безопасности</translation>
    </message>
    <!-- modules/user_access/qt/user_access_panel.cpp -->
    <message>
        <source>Access rights</source>
        <translation>Права доступа</translation>
    </message>
    <message>
        <source>Permissions</source>
        <translation>Разрешения</translation>
    </message>
    <message>
        <source>Select a user to see its access rights</source>
        <translation>Выберите пользователя, чтобы увидеть его права доступа</translation>
    </message>
    <message>
        <source>View &amp; monitor</source>
        <translation>Просмотр и наблюдение</translation>
    </message>
    <message>
        <source>Control &amp; manual input</source>
        <translation>Управление и ручной ввод</translation>
    </message>
    <message>
        <source>Configure &amp; administer</source>
        <translation>Настройка и администрирование</translation>
    </message>
    <message>
        <source>Add user</source>
        <translation>Добавить пользователя</translation>
    </message>
    <message>
        <source>Reset password</source>
        <translation>Сбросить пароль</translation>
    </message>
    <message>
        <source>Editing requires the Administrator role</source>
        <translation>Редактирование требует роли администратора</translation>
    </message>
    <message>
        <source>Role</source>
        <translation>Роль</translation>
    </message>
    <!-- modules/transmission_rules/qt/transmission_rule_inspector.cpp -->
    <message>
        <source>Transmission rule</source>
        <translation>Правило ретрансляции</translation>
    </message>
    <message>
        <source>Select a transmission rule to edit it</source>
        <translation>Выберите правило ретрансляции для редактирования</translation>
    </message>
    <message>
        <source>Destination</source>
        <translation>Назначение</translation>
    </message>
    <message>
        <source>Information object address (IOA)</source>
        <translation>Адрес объекта информации (IOA)</translation>
    </message>
    <!-- modules/bulk_create/qt/bulk_create_preview_panel.cpp -->
    <message>
        <source>address out of range</source>
        <translation>адрес вне диапазона</translation>
    </message>
    <message>
        <source>out of range</source>
        <translation>вне диапазона</translation>
    </message>
    <message>
        <source>Name template</source>
        <translation>Шаблон имени</translation>
    </message>
    <message>
        <source>NodeId template</source>
        <translation>Шаблон NodeId</translation>
    </message>
    <message>
        <source>Start index</source>
        <translation>Начальный индекс</translation>
    </message>
    <message>
        <source>Index step</source>
        <translation>Шаг индекса</translation>
    </message>
    <message>
        <source>IOA start</source>
        <translation>Начальный IOA</translation>
    </message>
    <message>
        <source>IOA step</source>
        <translation>Шаг IOA</translation>
    </message>
    <message>
        <source>Status</source>
        <translation>Статус</translation>
    </message>
    <message>
        <source>new</source>
        <translation>новый</translation>
    </message>
    <!-- properties/transport/transport_dialog_model.cpp: connection types. -->
    <message>
        <source>TCP client</source>
        <translation>TCP-клиент</translation>
    </message>
    <message>
        <source>TCP server</source>
        <translation>TCP-сервер</translation>
    </message>
    <message>
        <source>UDP client</source>
        <translation>UDP-клиент</translation>
    </message>
    <message>
        <source>UDP server</source>
        <translation>UDP-сервер</translation>
    </message>
    <message>
        <source>Serial port</source>
        <translation>Последовательный порт</translation>
    </message>
    <message>
        <source>New items:</source>
        <translation>Новые:</translation>
    </message>
    <message>
        <source>Conflicts:</source>
        <translation>Конфликты:</translation>
    </message>
    <message>
        <source>Duplicate addresses:</source>
        <translation>Повтор адреса:</translation>
    </message>
    <message>
        <source>Out of range:</source>
        <translation>Вне диапазона:</translation>
    </message>
    <message>
        <source>exists</source>
        <translation>существует</translation>
    </message>
    <message>
        <source>conflict</source>
        <translation>конфликт</translation>
    </message>
    <message>
        <source>duplicate address</source>
        <translation>повтор адреса</translation>
    </message>
    <!-- modules/transmission/transmission_model.cpp: the Status column -->
    <message>
        <source>Duplicate address</source>
        <translation>Повтор адреса</translation>
    </message>
    <!-- modules/transmission/qt/transmission_destination_rail.cpp: the
         conflict count's tooltip on the open device's rail row (1128) -->
    <message>
        <source>Rules sharing an address</source>
        <translation>Правил с общим адресом</translation>
    </message>
    <!-- modules/table: reshell Trend (sparkline) column -->
    <message>
        <source>Trend</source>
        <translation>Тренд</translation>
    </message>
    <!-- modules/table/qt/table_toolbar.cpp -->
    <message>
        <source>Add signal</source>
        <translation>Добавить сигнал</translation>
    </message>
    <message>
        <source>To graph</source>
        <translation>На график</translation>
    </message>
    <!-- modules/graph/graph_empty_state.cpp: the hint over a graph that
         plots nothing yet (backlog 1125). -->
    <message>
        <source>No signals on the graph</source>
        <translation>На графике нет сигналов</translation>
    </message>
    <message>
        <source>Tick a signal in the Objects tree to plot it</source>
        <translation>Отметьте сигнал флажком в дереве «Объекты»</translation>
    </message>
    <!-- modules/inspector/qt/inspector_panel.cpp (event card) -->
    <message>
        <source>Acknowledged</source>
        <translation>Квитировано</translation>
    </message>
    <!-- modules/events/event_severity.cpp + qt/alarm_footer.cpp -->
    <message>
        <source>No unacknowledged events</source>
        <translation>Нет неквитированных событий</translation>
    </message>
    <message>
        <source>highest</source>
        <translation>наивысшая</translation>
    </message>
    <!-- modules/events/qt/event_filter_bar.cpp -->
    <message>
        <source>Unacknowledged only</source>
        <translation>Только неквитированные</translation>
    </message>
    <message>
        <source>Min. severity</source>
        <translation>Мин. важность</translation>
    </message>
    <message>
        <source>Area</source>
        <translation>Зона</translation>
    </message>
    <message>
        <source>All areas</source>
        <translation>Все зоны</translation>
    </message>
    <message>
        <source>All</source>
        <translation>Все</translation>
    </message>
    <!-- client_utils.cpp -->
    <message>
        <source>Local</source>
        <translation>Локальный</translation>
    </message>
    <message>
        <source>Value</source>
        <translation>Значение</translation>
    </message>
    <message>
        <source>Time</source>
        <translation>Время</translation>
    </message>
    <message>
        <source>Updated</source>
        <translation>Обновлен</translation>
    </message>
    <message>
        <source>events</source>
        <translation>событий</translation>
    </message>
    <message>
        <source>Telecontrol</source>
        <translation>Телеконтроль</translation>
    </message>
    <message>
        <source>Vidicon</source>
        <translation>Видикон</translation>
    </message>
    <!-- modules/vidicon/display/native/qt/vidicon_display_native_view.cpp:
         the object under the cursor carries an address the node-id parser
         rejects. A format, so the placeholder is {} rather than %1. -->
    <message>
        <source>Invalid Vidicon object address: {}.</source>
        <translation>Неверный адрес объекта Видикон: {}.</translation>
    </message>
    <message>
        <source>The object is still loading. Try again.</source>
        <translation>Объект ещё загружается. Повторите попытку.</translation>
    </message>
    <message>
        <source>Manual input is not available for this object.</source>
        <translation>Ручной ввод для этого объекта недоступен.</translation>
    </message>
    <message>
        <source>Control is not available for this object.</source>
        <translation>Управление для этого объекта недоступно.</translation>
    </message>
    <message>
        <source>This display cannot be opened: {}.</source>
        <translation>Эту мнемосхему нельзя открыть: {}.</translation>
    </message>
    <!-- modules/modus/qt/modus_view.cpp: shown in place of the schematic when
         the ActiveX component is absent. Prose only — the markup and the two
         <a href> targets stay in the code, and each link caption is its own
         message so it can be substituted into the sentence below. -->
    <message>
        <source>The Modus ActiveX component used to display Modus schematics is missing.</source>
        <translation>Компонент Modus ActiveX для отображения мнемосхем Modus не установлен.</translation>
    </message>
    <message>
        <source>Download the free version of the component from the {} or enable the experimental {}.</source>
        <translation>Загрузите бесплатную версию компонента с {} или включите экспериментальное {}.</translation>
    </message>
    <message>
        <source>manufacturer&apos;s website</source>
        <translation>сайта производителя</translation>
    </message>
    <message>
        <source>built-in rendering</source>
        <translation>встроенное отображение</translation>
    </message>
    <!-- modules/events/event_view.cpp: the severity filter box rejects a value
         outside the range. -->
    <message>
        <source>Enter a number from {} to {}.</source>
        <translation>Введите число от {} до {}.</translation>
    </message>
    <message>
        <source>Loading</source>
        <translation>Загрузка</translation>
    </message>
    <!-- action_manager.cpp: category titles. "Create new" rather than "New":
         the category is a menu group label and takes «Создание», while the
         three Translate("New") action call sites take «Новый». One source
         cannot carry both — Translate() has no disambiguating context. -->
    <message>
        <source>Create new</source>
        <translation>Создание</translation>
    </message>
    <message>
        <source>Open</source>
        <translation>Открыть</translation>
    </message>
    <message>
        <source>Item</source>
        <translation>Сигнал</translation>
    </message>
    <message>
        <source>Object</source>
        <translation>Объект</translation>
    </message>
    <message>
        <source>Device</source>
        <translation>Устройство</translation>
    </message>
    <message>
        <source>Options</source>
        <translation>Настройки</translation>
    </message>
    <message>
        <source>Export</source>
        <translation>Экспорт</translation>
    </message>
    <message>
        <source>Misc</source>
        <translation>Прочее</translation>
    </message>
    <message>
        <source>Window</source>
        <translation>Окно</translation>
    </message>
    <message>
        <source>Period</source>
        <translation>Период</translation>
    </message>
    <!-- modules/display_frame/qt/display_frame.cpp (reshell display toolbar) -->
    <message>
        <source>Live</source>
        <translation>Онлайн</translation>
    </message>
    <message>
        <source>Zoom in</source>
        <translation>Увеличить</translation>
    </message>
    <message>
        <source>Zoom out</source>
        <translation>Уменьшить</translation>
    </message>
    <message>
        <source>Fit</source>
        <translation>По размеру</translation>
    </message>
    <message>
        <source>Fit to window</source>
        <translation>Вписать в окно</translation>
    </message>
    <message>
        <source>Actual size</source>
        <translation>Реальный размер</translation>
    </message>
    <message>
        <source>Export image</source>
        <translation>Экспорт изображения</translation>
    </message>
    <!-- modules/inspector/qt/inspector_panel.cpp + main_window (Inspector dock) -->
    <message>
        <source>Inspector</source>
        <translation>Инспектор</translation>
    </message>
    <message>
        <source>Select an element to inspect it</source>
        <translation>Выберите элемент для просмотра</translation>
    </message>
    <message>
        <source>Measurements</source>
        <translation>Измерения</translation>
    </message>
    <message>
        <source>Limits</source>
        <translation>Уставки</translation>
    </message>
    <message>
        <source>HiHi</source>
        <translation>Верхняя аварийная</translation>
    </message>
    <!-- modules/events/event_timeline.cpp (Inspector alarm-card History) -->
    <message>
        <source>History</source>
        <translation>История</translation>
    </message>
    <message>
        <source>Raised</source>
        <translation>Возникло</translation>
    </message>
    <message>
        <source>Received by the server</source>
        <translation>Принято сервером</translation>
    </message>
    <message>
        <source>Awaiting acknowledgement</source>
        <translation>Ожидает квитирования</translation>
    </message>
    <message>
        <source>Hi</source>
        <translation>Верхняя</translation>
    </message>
    <message>
        <source>Lo</source>
        <translation>Нижняя</translation>
    </message>
    <message>
        <source>LoLo</source>
        <translation>Нижняя аварийная</translation>
    </message>
    <message>
        <source>This object cannot be controlled</source>
        <translation>Объектом нельзя управлять</translation>
    </message>
    <message>
        <source>The signal has no output channel</source>
        <translation>У сигнала нет канала управления</translation>
    </message>
    <message>
        <source>Controlling requires the Control privilege</source>
        <translation>Для управления требуется право «Управление»</translation>
    </message>
    <!-- modules/events/event_view.cpp (disabled-command reasons) -->
    <message>
        <source>Select an event to acknowledge</source>
        <translation>Выберите событие для квитирования</translation>
    </message>
    <message>
        <source>The selected events are already acknowledged</source>
        <translation>Выбранные события уже квитированы</translation>
    </message>
    <message>
        <source>Nothing is waiting to be acknowledged</source>
        <translation>Нет неквитированных событий</translation>
    </message>
    <!-- modules/events/alarm_state.cpp: ISA-18.2 alarm states (backlog 1117). -->
    <message>
        <source>Active, unacknowledged</source>
        <translation>Активно, не квитировано</translation>
    </message>
    <message>
        <source>Active, acknowledged</source>
        <translation>Активно, квитировано</translation>
    </message>
    <message>
        <source>Returned to normal, unacknowledged</source>
        <translation>В норме, не квитировано</translation>
    </message>
    <message>
        <source>Returned to normal</source>
        <translation>В норме</translation>
    </message>
    <message>
        <source>Event, unacknowledged</source>
        <translation>Событие, не квитировано</translation>
    </message>
    <message>
        <source>Event, acknowledged</source>
        <translation>Событие, квитировано</translation>
    </message>
    <message>
        <source>No event shown here is waiting to be acknowledged</source>
        <translation>Среди показанных событий нет неквитированных</translation>
    </message>
    <message>
        <source>Acknowledge the {} events shown in this journal? Events hidden by its filters stay unacknowledged.</source>
        <translation>Квитировать события, показанные в журнале ({})? События, скрытые фильтрами, останутся неквитированными.</translation>
    </message>
    <!-- modules/events/acknowledge_permission.cpp (every acknowledge command) -->
    <message>
        <source>Acknowledging requires the Control or Configure privilege</source>
        <translation>Для квитирования требуется право «Управление» или «Настройка конфигурации»</translation>
    </message>
    <!-- modules/display_frame/qt/display_frame.cpp (bay strips) -->
    <message>
        <source>Recent events</source>
        <translation>Последние события</translation>
    </message>
    <message>
        <source>Control…</source>
        <translation>Управление…</translation>
    </message>
    <!-- modules/faceplate/qt/faceplate_selection_panel.cpp (the Inspector's Faceplate section) -->
    <message>
        <source>Faceplate</source>
        <translation>Лицевая панель</translation>
    </message>
    <!-- modules/device_diagnostics/qt/device_diagnostics_panel.cpp + main_window (Device diagnostics dock) -->
    <message>
        <source>Device diagnostics</source>
        <translation>Диагностика устройства</translation>
    </message>
    <message>
        <source>Select a device to see its diagnostics</source>
        <translation>Выберите устройство для просмотра диагностики</translation>
    </message>
    <message>
        <source>Link up</source>
        <translation>Связь есть</translation>
    </message>
    <message>
        <source>Link down</source>
        <translation>Нет связи</translation>
    </message>
    <message>
        <source>Disabled</source>
        <translation>Отключено</translation>
    </message>
    <message>
        <source>no response from device</source>
        <translation>устройство не отвечает</translation>
    </message>
    <message>
        <source>Phase</source>
        <translation>Этап</translation>
    </message>
    <message>
        <source>Start time</source>
        <translation>Начало</translation>
    </message>
    <message>
        <source>Duration</source>
        <translation>Длительность</translation>
    </message>
    <message>
        <source>Request</source>
        <translation>Запрос</translation>
    </message>
    <message>
        <source>Succeeded</source>
        <translation>Выполнен</translation>
    </message>
    <message>
        <source>In progress</source>
        <translation>Выполняется</translation>
    </message>
    <message>
        <source>link is up; the device does not answer</source>
        <translation>соединение работает, устройство не отвечает</translation>
    </message>
    <message>
        <source>the link is down</source>
        <translation>соединение не работает</translation>
    </message>
    <message>
        <source>Connection state</source>
        <translation>Состояние соединения</translation>
    </message>
    <message>
        <source>ms</source>
        <translation>мс</translation>
    </message>
    <message>
        <source>device is not polled</source>
        <translation>устройство не опрашивается</translation>
    </message>
    <message>
        <source>Counters</source>
        <translation>Счётчики</translation>
    </message>
    <message>
        <source>Actions</source>
        <translation>Действия</translation>
    </message>
    <message>
        <source>Metrics trend</source>
        <translation>График метрик</translation>
    </message>
    <message>
        <source>Filter</source>
        <translation>Фильтр</translation>
    </message>
    <message>
        <source>Revert</source>
        <translation>Откатить</translation>
    </message>
    <message>
        <source>Apply</source>
        <translation>Применить</translation>
    </message>
    <message>
        <source>General</source>
        <translation>Общие</translation>
    </message>
    <message>
        <source>Unsaved changes</source>
        <translation>Несохранённые изменения</translation>
    </message>
    <message>
        <source>Don&apos;t apply</source>
        <translation>Не применять</translation>
    </message>
    <message>
        <source>&quot;{}&quot; has changes that were not applied. Apply them before closing?</source>
        <translation>Изменения в «{}» не применены. Применить их перед закрытием?</translation>
    </message>
    <message>
        <source>Address map</source>
        <translation>Карта адресов</translation>
    </message>
    <!-- Address-map Direction column, shown when a device both polls and
         retransmits (backlog 1075). -->
    <message>
        <source>Direction</source>
        <translation>Направление</translation>
    </message>
    <message>
        <source>Polled</source>
        <translation>Опрос</translation>
    </message>
    <message>
        <source>Retransmitted</source>
        <translation>Ретрансляция</translation>
    </message>
    <message>
        <source>Reconnect</source>
        <translation>Переподключить</translation>
    </message>
    <message>
        <source>Reconnect now</source>
        <translation>Переподключить сейчас</translation>
    </message>
    <message>
        <source>Your account cannot issue control commands on this link</source>
        <translation>Учётная запись не имеет права управления этой связью</translation>
    </message>
    <!-- The IEC 60870-5-104 link section: its heading, its nine APCI rows and
         the two value vocabularies they render (link state, t1 flag). These
         reach Translate() as ProtocolField/ProtocolDiagnostics table fields
         rather than as literals at the call site, so no catalog check could see
         them and no capture rendered them - the fixture had no link until
         2026-08-23, and the section is drawn only for a device that has one.
         The sequence-counter names keep the IEC 60870-5-104 V(S)/V(R) notation,
         which is the standard's own and is not translated. -->
    <message>
        <source>Link (IEC 60870-5-104)</source>
        <translation>Канал (МЭК 60870-5-104)</translation>
    </message>
    <message>
        <source>State</source>
        <translation>Состояние</translation>
    </message>
    <message>
        <source>Last connected</source>
        <translation>Последнее подключение</translation>
    </message>
    <message>
        <source>Round-trip</source>
        <translation>Время отклика</translation>
    </message>
    <message>
        <source>Send seq V(S)</source>
        <translation>Счётчик передачи V(S)</translation>
    </message>
    <message>
        <source>Recv seq V(R)</source>
        <translation>Счётчик приёма V(R)</translation>
    </message>
    <message>
        <source>Acknowledged to</source>
        <translation>Подтверждено до</translation>
    </message>
    <message>
        <source>Unacknowledged frames</source>
        <translation>Неподтверждённых кадров</translation>
    </message>
    <message>
        <source>Retransmits in window</source>
        <translation>Повторов в окне</translation>
    </message>
    <message>
        <source>t1 timeout</source>
        <translation>Таймаут t1</translation>
    </message>
    <!-- Iec60870LinkStateLabel: the APCI state names. -->
    <message>
        <source>Starting</source>
        <translation>Запуск</translation>
    </message>
    <message>
        <source>Running</source>
        <translation>Работает</translation>
    </message>
    <message>
        <source>Test</source>
        <translation>Тест</translation>
    </message>
    <message>
        <source>Closed</source>
        <translation>Закрыт</translation>
    </message>
    <message>
        <source>Closed / in service</source>
        <translation>Включено / в работе</translation>
    </message>
    <message>
        <source>Open / not in service</source>
        <translation>Отключено / не в работе</translation>
    </message>
    <message>
        <source>Energized</source>
        <translation>Под напряжением</translation>
    </message>
    <message>
        <source>Selected</source>
        <translation>Выбрано</translation>
    </message>
    <message>
        <source>Old display runtime: bad values may not be marked</source>
        <translation>Устаревший модуль отображения мнемосхем: недостоверные значения могут не отмечаться</translation>
    </message>
    <message>
        <source>Unknown</source>
        <translation>Неизвестно</translation>
    </message>
    <!-- The t1 flag reads as a condition rather than as true/false. -->
    <message>
        <source>expired</source>
        <translation>истёк</translation>
    </message>
    <message>
        <source>ok</source>
        <translation>норма</translation>
    </message>
    <message>
        <source>Not available for the current selection</source>
        <translation>Недоступно для текущего выделения</translation>
    </message>
    <message>
        <source>Open log</source>
        <translation>Открыть журнал</translation>
    </message>
    <message>
        <source>Pause</source>
        <translation>Пауза</translation>
    </message>
    <message>
        <source>Resume</source>
        <translation>Продолжить</translation>
    </message>
    <message>
        <source>Clear</source>
        <translation>Очистить</translation>
    </message>
    <message>
        <source>Save trace</source>
        <translation>Сохранить трассу</translation>
    </message>
    <message>
        <source>Filter title or id</source>
        <translation>Фильтр по имени или ID</translation>
    </message>
    <message>
        <source>Signal</source>
        <translation>Сигнал</translation>
    </message>
    <message>
        <source>Type</source>
        <translation>Тип</translation>
    </message>
    <message>
        <source>Messages RX</source>
        <translation>Сообщений принято</translation>
    </message>
    <message>
        <source>Messages TX</source>
        <translation>Сообщений передано</translation>
    </message>
    <message>
        <source>Bytes RX</source>
        <translation>Байт принято</translation>
    </message>
    <message>
        <source>Bytes TX</source>
        <translation>Байт передано</translation>
    </message>
    <message>
        <source>Interrogations</source>
        <translation>Опросов</translation>
    </message>
    <message>
        <source>Clock syncs</source>
        <translation>Синхронизаций часов</translation>
    </message>
    <message>
        <source>Polls over period</source>
        <translation>Опросов дольше периода</translation>
    </message>
    <message>
        <source>Opens the Control dialog.</source>
        <translation>Открывает окно управления.</translation>
    </message>
    <message>
        <source>Opens the Control dialog. The command is sent in two stages, select then execute, and you confirm it before it is executed.</source>
        <translation>Открывает окно управления. Команда отправляется в два этапа — выбор и исполнение; перед исполнением запрашивается подтверждение.</translation>
    </message>
    <message>
        <source>Opens the Control dialog. The command is sent in two stages, select then execute, without confirmation.</source>
        <translation>Открывает окно управления. Команда отправляется в два этапа — выбор и исполнение — без подтверждения.</translation>
    </message>
    <message>
        <source>Opens the Control dialog. You confirm the command before it is sent.</source>
        <translation>Открывает окно управления. Перед отправкой команды запрашивается подтверждение.</translation>
    </message>
    <message>
        <source>Opens the Control dialog. The command is sent without confirmation.</source>
        <translation>Открывает окно управления. Команда отправляется без подтверждения.</translation>
    </message>
    <message>
        <source>Create</source>
        <translation>Создать</translation>
    </message>
    <message>
        <source>Edit</source>
        <translation>Редактирование</translation>
    </message>
    <message>
        <source>Function</source>
        <translation>Функция</translation>
    </message>
    <message>
        <source>Interval</source>
        <translation>Интервал</translation>
    </message>
    <!-- actions.cpp: create actions -->
    <message>
        <source>Multiple Create...</source>
        <translation>Серийное создание...</translation>
    </message>
    <message>
        <source>Transmission Rules...</source>
        <translation>Правила ретрансляции...</translation>
    </message>
    <message>
        <source>No device is configured to receive transmission rules.</source>
        <translation>Нет устройства, настроенного на прием правил ретрансляции.</translation>
    </message>
    <message>
        <source>Receiving device</source>
        <translation>Принимающее устройство</translation>
    </message>
    <message>
        <source>Service Items...</source>
        <translation>Сервисные объекты...</translation>
    </message>
    <message>
        <source>IEC 60870-101 Link</source>
        <translation>Канал IEC 60870-101</translation>
    </message>
    <message>
        <source>IEC 60870-104 Link</source>
        <translation>Канал IEC 60870-104</translation>
    </message>
    <message>
        <source>Folder</source>
        <translation>Папка</translation>
    </message>
    <message>
        <source>Create Folder...</source>
        <translation>Создать папку...</translation>
    </message>
    <message>
        <source>File</source>
        <translation>Файл</translation>
    </message>
    <message>
        <source>Add File...</source>
        <translation>Добавить файл...</translation>
    </message>
    <!-- actions.cpp: open/view actions -->
    <message>
        <source>Graph</source>
        <translation>График</translation>
    </message>
    <!-- modules/graph/graph_setup_dialog.cpp: the dialog's own title. -->
    <message>
        <source>Graph Setup</source>
        <translation>Настройка графика</translation>
    </message>
    <!-- modules/graph/graph_setup_dialog.cpp: the form's two row labels
         (backlog 1051). -->
    <message>
        <source>Color:</source>
        <translation>Цвет:</translation>
    </message>
    <message>
        <source>Line weight:</source>
        <translation>Толщина линии:</translation>
    </message>
    <message>
        <source>Data</source>
        <translation>Данные</translation>
    </message>
    <message>
        <source>Display</source>
        <translation>Мнемосхема</translation>
    </message>
    <message>
        <source>Table</source>
        <translation>Таблица</translation>
    </message>
    <message>
        <source>Summary</source>
        <translation>Сводка</translation>
    </message>
    <message>
        <source>Events</source>
        <translation>События</translation>
    </message>
    <message>
        <source>Group Table</source>
        <translation>Групповая таблица</translation>
    </message>
    <!-- actions.cpp: item actions -->
    <message>
        <source>Acknowledge</source>
        <translation>Квитирование</translation>
    </message>
    <message>
        <source>Unlock</source>
        <translation>Разблокировать</translation>
    </message>
    <message>
        <source>Control...</source>
        <translation>Управление...</translation>
    </message>
    <message>
        <source>Control</source>
        <translation>Управление</translation>
    </message>
    <message>
        <source>Manual Input...</source>
        <translation>Ручной ввод...</translation>
    </message>
    <message>
        <source>Manual Input</source>
        <translation>Ручной ввод</translation>
    </message>
    <message>
        <source>Limits...</source>
        <translation>Уставки...</translation>
    </message>
    <!-- actions.cpp: device actions -->
    <message>
        <source>Poll Device</source>
        <translation>Опрос устройства</translation>
    </message>
    <message>
        <source>Synchronize Clock</source>
        <translation>Синхронизация часов</translation>
    </message>
    <!-- actions.cpp: setup actions -->
    <message>
        <source>Print</source>
        <translation>Печать</translation>
    </message>
    <!-- actions.cpp: export actions -->
    <message>
        <source>Export to CSV</source>
        <translation>Экспорт в CSV</translation>
    </message>
    <message>
        <source>Export to Excel</source>
        <translation>Экспорт в Excel</translation>
    </message>
    <message>
        <source>Save as Image...</source>
        <translation>Сохранить как изображение...</translation>
    </message>
    <message>
        <source>PNG image</source>
        <translation>Изображение PNG</translation>
    </message>
    <message>
        <source>The image could not be saved.</source>
        <translation>Не удалось сохранить изображение.</translation>
    </message>
    <!-- actions.cpp: specific actions -->
    <message>
        <source>Watch</source>
        <translation>Наблюдение</translation>
    </message>
    <message>
        <source>Metrics</source>
        <translation>Метрики</translation>
    </message>
    <message>
        <source>Set Password...</source>
        <translation>Задать пароль...</translation>
    </message>
    <message>
        <source>Change Password...</source>
        <translation>Сменить пароль...</translation>
    </message>
    <message>
        <source>Change Password</source>
        <translation>Сменить пароль</translation>
    </message>
    <message>
        <source>Password</source>
        <translation>Пароль</translation>
    </message>
    <!-- Roles... on an account: grant and revoke its Roles (backlog 937). -->
    <message>
        <source>Roles...</source>
        <translation>Роли...</translation>
    </message>
    <message>
        <source>Roles of user %1. Rights at sign-in come from these roles only.</source>
        <translation>Роли пользователя %1. Права при входе определяются только ролями.</translation>
    </message>
    <message>
        <source>An added role takes effect at the next sign-in. When a role is removed, the Server closes the user&apos;s open sessions at once.</source>
        <translation>Добавленная роль действует со следующего входа. Если роль снята, Сервер сразу закрывает открытые сеансы пользователя.</translation>
    </message>
    <message>
        <source>Enable</source>
        <translation>Включить</translation>
    </message>
    <message>
        <source>Disable</source>
        <translation>Отключить</translation>
    </message>
    <!-- actions.cpp: view actions -->
    <message>
        <source>Acknowledge All</source>
        <translation>Квитировать все</translation>
    </message>
    <message>
        <source>Acknowledge all {} unacknowledged events? Every alarm on the whole system is acknowledged, for every workstation.</source>
        <translation>Квитировать все неквитированные события ({})? Будут квитированы все тревоги во всей системе, для всех рабочих мест.</translation>
    </message>
    <message>
        <source>Severity...</source>
        <translation>Важность...</translation>
    </message>
    <message>
        <source>Severity</source>
        <translation>Важность</translation>
    </message>
    <message>
        <source>Unacknowledged Only</source>
        <translation>Только неквитированные</translation>
    </message>
    <message>
        <source>Add Web Page...</source>
        <translation>Добавить веб-страницу...</translation>
    </message>
    <message>
        <source>Add Web Page</source>
        <translation>Добавить веб-страницу</translation>
    </message>
    <message>
        <source>Status Bar</source>
        <translation>Строка состояния</translation>
    </message>
    <message>
        <source>Event Panel</source>
        <translation>Панель событий</translation>
    </message>
    <message>
        <source>Save</source>
        <translation>Сохранить</translation>
    </message>
    <message>
        <source>Save As...</source>
        <translation>Сохранить как...</translation>
    </message>
    <!-- actions.cpp: period actions -->
    <message>
        <source>Current events</source>
        <translation>Текущие</translation>
    </message>
    <message>
        <source>15 min</source>
        <translation>15 мин</translation>
    </message>
    <message>
        <source>Hour</source>
        <translation>Час</translation>
    </message>
    <message>
        <source>Day</source>
        <translation>Сутки</translation>
    </message>
    <message>
        <source>Week</source>
        <translation>Неделя</translation>
    </message>
    <message>
        <source>Month</source>
        <translation>Месяц</translation>
    </message>
    <message>
        <source>Previous day</source>
        <translation>Предыдущие сутки</translation>
    </message>
    <message>
        <source>Previous week</source>
        <translation>Предыдущая неделя</translation>
    </message>
    <message>
        <source>Previous month</source>
        <translation>Предыдущий месяц</translation>
    </message>
    <message>
        <source>Custom...</source>
        <translation>Произвольный...</translation>
    </message>
    <message>
        <source>Custom</source>
        <translation>Произвольный</translation>
    </message>
    <!-- actions.cpp: interval actions -->
    <message>
        <source>1-Minute</source>
        <translation>1-Минутные</translation>
    </message>
    <message>
        <source>5 min</source>
        <translation>5 мин</translation>
    </message>
    <message>
        <source>30 min</source>
        <translation>30 мин</translation>
    </message>
    <message>
        <source>1-Hour</source>
        <translation>1-Часовые</translation>
    </message>
    <message>
        <source>12 hours</source>
        <translation>12 часов</translation>
    </message>
    <message>
        <source>1-Day</source>
        <translation>1-Суточные</translation>
    </message>
    <!-- actions.cpp: aggregation actions -->
    <message>
        <source>First</source>
        <translation>Первое</translation>
    </message>
    <message>
        <source>Last</source>
        <translation>Последнее</translation>
    </message>
    <message>
        <source>Count</source>
        <translation>Количество</translation>
    </message>
    <message>
        <source>Minimum</source>
        <translation>Минимум</translation>
    </message>
    <message>
        <source>Maximum</source>
        <translation>Максимум</translation>
    </message>
    <message>
        <source>Time Integral</source>
        <translation>Интеграл по времени</translation>
    </message>
    <!-- The Summary's consumption of a cumulative counter (SummaryModel::SetConsumption). -->
    <message>
        <source>Loading...</source>
        <translation>Загрузка...</translation>
    </message>
    <message>
        <source>Reports</source>
        <translation>Отчёты</translation>
    </message>
    <message>
        <source>The report is being built. Its results will open when it is ready.</source>
        <translation>Отчёт строится. Его результаты откроются, когда он будет готов.</translation>
    </message>
    <message>
        <source>The state of the report could not be read. Look for its results later.</source>
        <translation>Не удалось прочитать состояние отчёта. Проверьте его результаты позже.</translation>
    </message>
    <message>
        <source>Being built</source>
        <translation>Строится</translation>
    </message>
    <message>
        <source>Run Now</source>
        <translation>Построить сейчас</translation>
    </message>
    <message>
        <source>Show Results</source>
        <translation>Показать результаты</translation>
    </message>
    <message>
        <source>Period:</source>
        <translation>Период:</translation>
    </message>
    <message>
        <source>Save as Report</source>
        <translation>Сохранить как отчёт</translation>
    </message>
    <message>
        <source>Save as Report...</source>
        <translation>Сохранить как отчёт...</translation>
    </message>
    <message>
        <source>The report has no results yet.</source>
        <translation>У отчёта пока нет результатов.</translation>
    </message>
    <message>
        <source>The report's results could not be read: {}</source>
        <translation>Не удалось прочитать результаты отчёта: {}</translation>
    </message>
    <message>
        <source>Older results were not loaded: they are too large</source>
        <translation>Более ранние результаты не загружены: они слишком большие</translation>
    </message>
    <message>
        <source>Results that could not be read: {}</source>
        <translation>Не удалось прочитать результатов: {}</translation>
    </message>
    <message>
        <source>The summary has no object to report on. A report reads the history of configured objects, not of formulas.</source>
        <translation>В сводке нет объектов для отчёта. Отчёт читает историю объектов конфигурации, а не формул.</translation>
    </message>
    <message>
        <source>Columns with formulas cannot be reported and are left out: {}</source>
        <translation>Столбцы с формулами не войдут в отчёт: {}</translation>
    </message>
    <message>
        <source>Consumption</source>
        <translation>Расход</translation>
    </message>
    <!-- The Summary's "Compare with" submenu (SummaryComparison); the items
         complete the submenu's title: «Сравнить с» → «предыдущими сутками». -->
    <message>
        <source>Compare with</source>
        <translation>Сравнить с</translation>
    </message>
    <message>
        <source>Day earlier</source>
        <translation>Предыдущими сутками</translation>
    </message>
    <message>
        <source>Week earlier</source>
        <translation>Предыдущей неделей</translation>
    </message>
    <message>
        <source>Previous period</source>
        <translation>Предыдущим периодом</translation>
    </message>
    <!-- A comparison series' name after the item's (PeriodComparisonSuffix). -->
    <message>
        <source>a day earlier</source>
        <translation>на сутки раньше</translation>
    </message>
    <message>
        <source>a week earlier</source>
        <translation>на неделю раньше</translation>
    </message>
    <message>
        <source>previous period</source>
        <translation>предыдущий период</translation>
    </message>
    <!-- A comparison column's title: «Насос (с 14.11.2004 10:00)». -->
    <message>
        <source>from</source>
        <translation>с</translation>
    </message>
    <message>
        <source>Average</source>
        <translation>Среднее</translation>
    </message>
    <message>
        <source>Time Average</source>
        <translation>Среднее по времени</translation>
    </message>
    <!-- actions.cpp: edit actions -->
    <message>
        <source>Properties</source>
        <translation>Свойства</translation>
    </message>
    <message>
        <source>Element Properties</source>
        <translation>Свойства элемента</translation>
    </message>
    <message>
        <source>Elements</source>
        <translation>Элементы</translation>
    </message>
    <message>
        <source>Transmission Table</source>
        <translation>Таблица ретрансляции</translation>
    </message>
    <message>
        <source>Transmission</source>
        <translation>Ретрансляция</translation>
    </message>
    <message>
        <source>Create Portfolio</source>
        <translation>Создать портфолио</translation>
    </message>
    <message>
        <source>Add Items...</source>
        <translation>Добавить объекты...</translation>
    </message>
    <message>
        <source>Add Items</source>
        <translation>Добавить объекты</translation>
    </message>
    <message>
        <source>Rename</source>
        <translation>Переименовать</translation>
    </message>
    <message>
        <source>Copy</source>
        <translation>Копировать</translation>
    </message>
    <message>
        <source>Paste</source>
        <translation>Вставить</translation>
    </message>
    <message>
        <source>Delete</source>
        <translation>Удалить</translation>
    </message>
    <!-- main_menu_model.cpp -->
    <message>
        <source>&lt;No displays&gt;</source>
        <translation>&lt;Нет мнемосхем&gt;</translation>
    </message>
    <message>
        <source>&lt;No favourites&gt;</source>
        <translation>&lt;Нет избранного&gt;</translation>
    </message>
    <message>
        <source>The specified page is open in another window.</source>
        <translation>Указанная страница открыта в другом окне.</translation>
    </message>
    <message>
        <source>Restore</source>
        <translation>Восстановить</translation>
    </message>
    <message>
        <source>&lt;Trash is empty&gt;</source>
        <translation>&lt;Корзина пуста&gt;</translation>
    </message>
    <message>
        <source>New Table</source>
        <translation>Новая таблица</translation>
    </message>
    <message>
        <source>Custom Table</source>
        <translation>Произвольная таблица</translation>
    </message>
    <message>
        <source>Configuration</source>
        <translation>Конфигурация</translation>
    </message>
    <message>
        <source>New Custom Table</source>
        <translation>Новая произвольная таблица</translation>
    </message>
    <message>
        <source>New Data Table</source>
        <translation>Новая таблица данных</translation>
    </message>
    <message>
        <source>New Graph</source>
        <translation>Новый график</translation>
    </message>
    <message>
        <source>Bulk create</source>
        <translation>Массовое создание</translation>
    </message>
    <message>
        <source>Target and type</source>
        <translation>Назначение и тип</translation>
    </message>
    <message>
        <source>What to create</source>
        <translation>Что создавать</translation>
    </message>
    <message>
        <source>Data items</source>
        <translation>Элементы данных</translation>
    </message>
    <message>
        <source>Transmission rules</source>
        <translation>Правила ретрансляции</translation>
    </message>
    <message>
        <source>Item type</source>
        <translation>Тип элемента</translation>
    </message>
    <message>
        <source>Analog</source>
        <translation>ТИТ</translation>
    </message>
    <message>
        <source>Discrete</source>
        <translation>ТС</translation>
    </message>
    <message>
        <source>Source path template</source>
        <translation>Шаблон пути источника</translation>
    </message>
    <message>
        <source>No device</source>
        <translation>Без устройства</translation>
    </message>
    <message>
        <source>Empty: the objects are created without a source</source>
        <translation>Пусто: объекты создаются без источника</translation>
    </message>
    <message>
        <source>Object {n}</source>
        <translation>Объект {n}</translation>
    </message>
    <message>
        <source>Rule {n}</source>
        <translation>Правило {n}</translation>
    </message>
    <message>
        <source>Pattern</source>
        <translation>Шаблон</translation>
    </message>
    <message>
        <source>Naming and addressing</source>
        <translation>Именование и адресация</translation>
    </message>
    <message>
        <source>Review and create</source>
        <translation>Проверка и создание</translation>
    </message>
    <message>
        <source>Will create %1 of %2</source>
        <translation>Будет создано %1 из %2</translation>
    </message>
    <message>
        <source>New</source>
        <translation>Новый</translation>
    </message>
    <message>
        <source>Items</source>
        <translation>Объекты</translation>
    </message>
    <message>
        <source>Favourites</source>
        <translation>Избранное</translation>
    </message>
    <message>
        <source>Files</source>
        <translation>Файлы</translation>
    </message>
    <message>
        <source>Portfolio</source>
        <translation>Портфолио</translation>
    </message>
    <message>
        <source>Hardware</source>
        <translation>Оборудование</translation>
    </message>
    <message>
        <source>Event Journal</source>
        <translation>Журнал событий</translation>
    </message>
    <message>
        <source>Nodes</source>
        <translation>Узлы</translation>
    </message>
    <message>
        <source>Objects</source>
        <translation>Объекты</translation>
    </message>
    <message>
        <source>Devices</source>
        <translation>Устройства</translation>
    </message>
    <message>
        <source>Substation</source>
        <translation>Подстанция</translation>
    </message>
    <message>
        <source>Device log</source>
        <translation>Журнал устройства</translation>
    </message>
    <message>
        <source>Report</source>
        <translation>Отчет</translation>
    </message>
    <message>
        <source>Subsystems</source>
        <translation>Оборудование</translation>
    </message>
    <message>
        <source>Favorites</source>
        <translation>Избранное</translation>
    </message>
    <message>
        <source>CSV Files</source>
        <translation>Файлы CSV</translation>
    </message>
    <message>
        <source>Export completed. Open the file now?</source>
        <translation>Экспорт завершен. Открыть файл сейчас?</translation>
    </message>
    <message>
        <source>Export failed.</source>
        <translation>Ошибка при экспорте.</translation>
    </message>
    <!-- modules/export/configuration/excel_configuration_commands.cpp: wraps
         whichever reader error above it was thrown, with the CSV position. -->
    <message>
        <source>&lt;Group&gt;</source>
        <translation>&lt;Группа&gt;</translation>
    </message>
    <message>
        <source>Formats</source>
        <translation>Форматы</translation>
    </message>
    <message>
        <source>Simulated Signals</source>
        <translation>Имитационные сигналы</translation>
    </message>
    <message>
        <source>Users</source>
        <translation>Пользователи</translation>
    </message>
    <message>
        <source>Description</source>
        <translation>Описание</translation>
    </message>
    <message>
        <source>Roles</source>
        <translation>Роли</translation>
    </message>
    <message>
        <source>Members</source>
        <translation>Участники</translation>
    </message>
    <message>
        <source>Password policy</source>
        <translation>Политика паролей</translation>
    </message>
    <message>
        <source>Audit log</source>
        <translation>Журнал аудита</translation>
    </message>
    <!-- The Audit log's columns and its reading of the Server's method audits
         (modules/events/event_view.cpp, audit_entry.cpp; backlog 1127).
         Actions are nouns: the record says what was done, not a command. -->
    <message>
        <source>Who</source>
        <translation>Кто</translation>
    </message>
    <message>
        <source>Result</source>
        <translation>Результат</translation>
    </message>
    <message>
        <source>Applied</source>
        <translation>Выполнено</translation>
    </message>
    <message>
        <source>Denied</source>
        <translation>Отказано</translation>
    </message>
    <message>
        <source>Adding a user</source>
        <translation>Добавление пользователя</translation>
    </message>
    <message>
        <source>Modifying a user</source>
        <translation>Изменение пользователя</translation>
    </message>
    <message>
        <source>Removing a user</source>
        <translation>Удаление пользователя</translation>
    </message>
    <message>
        <source>Changing a password</source>
        <translation>Смена пароля</translation>
    </message>
    <message>
        <source>Verifying a password</source>
        <translation>Проверка пароля</translation>
    </message>
    <message>
        <source>Adding a role</source>
        <translation>Добавление роли</translation>
    </message>
    <message>
        <source>Removing a role</source>
        <translation>Удаление роли</translation>
    </message>
    <message>
        <source>Adding to a role</source>
        <translation>Включение в роль</translation>
    </message>
    <message>
        <source>Removing from a role</source>
        <translation>Исключение из роли</translation>
    </message>
    <message>
        <source>Changing the alarm letters</source>
        <translation>Изменение писем о тревогах</translation>
    </message>
    <message>
        <source>Sending a test letter</source>
        <translation>Отправка проверочного письма</translation>
    </message>
    <message>
        <source>Changing the alarm SMS</source>
        <translation>Изменение SMS о тревогах</translation>
    </message>
    <message>
        <source>Sending a test SMS</source>
        <translation>Отправка проверочной SMS</translation>
    </message>
    <message>
        <source>Publishing a display</source>
        <translation>Публикация мнемосхемы</translation>
    </message>
    <message>
        <source>Discarding a display draft</source>
        <translation>Удаление черновика мнемосхемы</translation>
    </message>
    <message>
        <source>Length</source>
        <translation>Длина</translation>
    </message>
    <message>
        <source>Any length</source>
        <translation>Любая длина</translation>
    </message>
    <message>
        <source>Must contain</source>
        <translation>Должен содержать</translation>
    </message>
    <message>
        <source>Upper-case letter</source>
        <translation>Заглавную букву</translation>
    </message>
    <message>
        <source>Lower-case letter</source>
        <translation>Строчную букву</translation>
    </message>
    <message>
        <source>Digit</source>
        <translation>Цифру</translation>
    </message>
    <message>
        <source>Special character</source>
        <translation>Специальный символ</translation>
    </message>
    <message>
        <source>The password policy could not be read.</source>
        <translation>Не удалось прочитать политику паролей.</translation>
    </message>
    <message>
        <source>The password is too short</source>
        <translation>Пароль слишком короткий</translation>
    </message>
    <message>
        <source>The password is too long</source>
        <translation>Пароль слишком длинный</translation>
    </message>
    <message>
        <source>The password needs an upper-case letter</source>
        <translation>В пароле нужна заглавная буква</translation>
    </message>
    <message>
        <source>The password needs a lower-case letter</source>
        <translation>В пароле нужна строчная буква</translation>
    </message>
    <message>
        <source>The password needs a digit</source>
        <translation>В пароле нужна цифра</translation>
    </message>
    <message>
        <source>The password needs a special character</source>
        <translation>В пароле нужен специальный символ</translation>
    </message>
    <message>
        <source>Standard role</source>
        <translation>Стандартная</translation>
    </message>
    <message>
        <source>Custom role</source>
        <translation>Произвольная</translation>
    </message>
    <message>
        <source>Enabled</source>
        <translation>Включено</translation>
    </message>
    <message>
        <source>None</source>
        <translation>Нет</translation>
    </message>
    <message>
        <source>Databases</source>
        <translation>Базы данных</translation>
    </message>
    <message>
        <source>Export Configuration...</source>
        <translation>Экспорт конфигурации...</translation>
    </message>
    <message>
        <source>Import Configuration...</source>
        <translation>Импорт конфигурации...</translation>
    </message>
    <message>
        <source>Connect to Server...</source>
        <translation>Подключиться к серверу...</translation>
    </message>
    <message>
        <source>Disconnect from Server</source>
        <translation>Отключиться от сервера</translation>
    </message>
    <message>
        <source>More</source>
        <translation>Дополнительно</translation>
    </message>
    <message>
        <source>Page</source>
        <translation>Страница</translation>
    </message>
    <message>
        <source>Add to Favourites</source>
        <translation>Добавить в избранное</translation>
    </message>
    <message>
        <source>Close</source>
        <translation>Закрыть</translation>
    </message>
    <message>
        <source>Split Horizontally</source>
        <translation>Разделить горизонтально</translation>
    </message>
    <message>
        <source>Split Vertically</source>
        <translation>Разделить вертикально</translation>
    </message>
    <message>
        <source>Control Confirmation</source>
        <translation>Подтверждение управления</translation>
    </message>
    <message>
        <source>Control Success Message</source>
        <translation>Сообщение об успехе управления</translation>
    </message>
    <message>
        <source>Show Events on Arrival</source>
        <translation>Показывать события при поступлении</translation>
    </message>
    <message>
        <source>Hide Events on Acknowledge</source>
        <translation>Скрывать события при квитировании</translation>
    </message>
    <message>
        <source>Flash Main Window on Event</source>
        <translation>Мигание окна при событии</translation>
    </message>
    <message>
        <source>Sound Alarm on Event</source>
        <translation>Звуковое оповещение при событии</translation>
    </message>
    <message>
        <source>Open Displays Folder</source>
        <translation>Открыть папку мнемосхем</translation>
    </message>
    <message>
        <source>Style</source>
        <translation>Стиль</translation>
    </message>
    <message>
        <source>Documentation</source>
        <translation>Документация</translation>
    </message>
    <message>
        <source>Debug Information</source>
        <translation>Отладочная информация</translation>
    </message>
    <message>
        <source>About...</source>
        <translation>О программе...</translation>
    </message>
    <message>
        <source>About Qt...</source>
        <translation>О Qt...</translation>
    </message>
    <message>
        <source>Help</source>
        <translation>Справка</translation>
    </message>
    <!-- main_window_commands.cpp -->
    <message>
        <source>Name:</source>
        <translation>Имя:</translation>
    </message>
    <!-- selection_commands.cpp -->
    <!-- events/event_view.cpp -->
    <message>
        <source>Message</source>
        <translation>Сообщение</translation>
    </message>
    <message>
        <source>User</source>
        <translation>Пользователь</translation>
    </message>
    <message>
        <source>Acknowledged By</source>
        <translation>Квитировал</translation>
    </message>
    <message>
        <source>Acknowledge Time</source>
        <translation>Время квитирования</translation>
    </message>
    <message>
        <source>No data to export.</source>
        <translation>Нет данных для экспорта.</translation>
    </message>
    <message>
        <source>Export error.</source>
        <translation>Ошибка экспорта.</translation>
    </message>
    <message>
        <source>Minimum severity threshold (0 = all events):</source>
        <translation>Минимальный порог важности (0 = все события):</translation>
    </message>
    <!-- events/event_table_model.cpp -->
    <message>
        <source>Current Events</source>
        <translation>Текущие события</translation>
    </message>
    <message>
        <source>Event Journal for Day</source>
        <translation>Журнал событий за сутки</translation>
    </message>
    <message>
        <source>Event Journal for Week</source>
        <translation>Журнал событий за неделю</translation>
    </message>
    <message>
        <source>Event Journal for Month</source>
        <translation>Журнал событий за месяц</translation>
    </message>
    <message>
        <source>Event Journal for Previous Day</source>
        <translation>Журнал событий за предыдущие сутки</translation>
    </message>
    <message>
        <source>Event Journal for Previous Week</source>
        <translation>Журнал событий за предыдущую неделю</translation>
    </message>
    <message>
        <source>Event Journal for Previous Month</source>
        <translation>Журнал событий за предыдущий месяц</translation>
    </message>
    <!-- favorites/favourites_view.cpp -->
    <message>
        <source>URL:</source>
        <translation>URL:</translation>
    </message>
    <!-- filesystem/filesystem_commands.cpp -->
    <message>
        <source>The file has an invalid format.</source>
        <translation>Файл имеет неверный формат.</translation>
    </message>
    <message>
        <source>Unknown file type.</source>
        <translation>Неизвестный тип файла.</translation>
    </message>
    <!-- properties/transport/qt/transport_dialog.cpp -->
    <message>
        <source>The port must be a number from 1 to 65535.</source>
        <translation>Порт должен быть числом от 1 до 65535.</translation>
    </message>
    <message>
        <source>Failed to download file from server.</source>
        <translation>Не удалось загрузить файл с сервера.</translation>
    </message>
    <message>
        <source>Failed to read file.</source>
        <translation>Не удалось прочитать файл.</translation>
    </message>
    <!-- services/task_manager_impl.cpp -->
    <message>
        <source>Insert</source>
        <translation>Вставка</translation>
    </message>
    <!-- services/task_manager_impl.cpp: task titles, which head the local
         event reporting each task's result (backlog 850). -->
    <message>
        <source>Modifying {}</source>
        <translation>Изменение {}</translation>
    </message>
    <message>
        <source>Deleting {}</source>
        <translation>Удаление {}</translation>
    </message>
    <message>
        <source>{} of type {} from {} to {}</source>
        <translation>{} типа {} от {} к {}</translation>
    </message>
    <message>
        <source>Adding reference</source>
        <translation>Добавление ссылки</translation>
    </message>
    <message>
        <source>Deleting reference</source>
        <translation>Удаление ссылки</translation>
    </message>
    <!-- services/connection_state_reporter.cpp -->
    <message>
        <source>Disconnecting from server {}.</source>
        <translation>Отключение от сервера {}.</translation>
    </message>
    <message>
        <source>Disconnected from server {}. These credentials are being used to log in from another workstation.</source>
        <translation>Отключено от сервера {}. С этими учётными данными выполнен вход на другом рабочем месте.</translation>
    </message>
    <message>
        <source>Connection to server {} lost. {}. Reconnecting in {} seconds.</source>
        <translation>Соединение с сервером {} потеряно. {}. Повторное подключение через {} с.</translation>
    </message>
    <!-- Backlog 848: modules/events/event_module.cpp names a refused
         acknowledgement in the local event that reports it. -->
    <message>
        <source>Event acknowledgement</source>
        <translation>Квитирование событий</translation>
    </message>
    <!-- Backlog 850: format strings that reached the operator in English
         because they were literals (rule 5 of
         tools/check_untranslated_ui_strings.py). -->
    <message>
        <source>Unlocking {}</source>
        <translation>Разблокировка {}</translation>
    </message>
    <message>
        <source>Display for item &quot;{}&quot; was not found.</source>
        <translation>Мнемосхема для сигнала «{}» не найдена.</translation>
    </message>
    <message>
        <source>Changing password for user {}</source>
        <translation>Смена пароля пользователя {}</translation>
    </message>
    <message>
        <source>Changing roles of user {}</source>
        <translation>Изменение ролей пользователя {}</translation>
    </message>
    <!-- The Server refuses a change to root's password when the server
         computer configures it (Bad_NotWritable); the Client says where it is
         changed instead. -->
    <message>
        <source>The root password is set on the server computer and cannot be changed from the Client. Change it there with: scada-setup set-password --root-password &lt;new password&gt;</source>
        <translation>Пароль root задаётся на компьютере Сервера и не может быть изменён из Клиента. Измените его там командой: scada-setup set-password --root-password &lt;новый пароль&gt;</translation>
    </message>
    <!-- The same refusal for the inter-process service account svc (backlog 882). -->
    <message>
        <source>The service account&apos;s password is set on the server computer and cannot be changed from the Client. Change it there with: scada-setup set-password --svc-password &lt;new password&gt;</source>
        <translation>Пароль служебной учётной записи задаётся на компьютере Сервера и не может быть изменён из Клиента. Измените его там командой: scada-setup set-password --svc-password &lt;новый пароль&gt;</translation>
    </message>
    <message>
        <source>This is a service account managed on the server computer; it cannot be changed from the Client.</source>
        <translation>Это служебная учётная запись, которой управляют на компьютере Сервера; изменить её из Клиента нельзя.</translation>
    </message>
    <!-- A 2.6 Client connected to a 2.5.7 Server, which lacks the 2.6-only services (backlog 1009). -->
    <message>
        <source>The Server does not support this. It requires Server version 2.6 or later.</source>
        <translation>Сервер этого не поддерживает: нужен Сервер версии 2.6 или новее.</translation>
    </message>
    <!-- modules/summary/summary_model.cpp: a Server before 2.6 computes these aggregates the old way (backlog 1071). -->
    <message>
        <source>On a Server before version 2.6 the result may be wrong: a maximum below zero is shown as about 0, and Bad-quality values are counted too.</source>
        <translation>На Сервере версии ниже 2.6 результат может быть неверным: отрицательный максимум показывается как примерно 0, а недостоверные значения тоже учитываются.</translation>
    </message>
    <message>
        <source>On a Server before version 2.6 the result may be wrong: Bad-quality values are counted too.</source>
        <translation>На Сервере версии ниже 2.6 результат может быть неверным: недостоверные значения тоже учитываются.</translation>
    </message>
    <message>
        <source>The user list cannot be read. It requires the Administrator role and a Server of version 2.6 or later.</source>
        <translation>Список пользователей не удаётся прочитать: для этого нужны роль администратора и Сервер версии 2.6 или новее.</translation>
    </message>
    <message>
        <source>The account status cannot be read from the Server. A Server older than version 2.6 cannot disable accounts.</source>
        <translation>Состояние учётной записи не удаётся прочитать с Сервера. Сервер версии ниже 2.6 не умеет отключать учётные записи.</translation>
    </message>
    <message>
        <source>The roles cannot be read from the Server. A Server older than version 2.6 has no roles.</source>
        <translation>Роли не удаётся прочитать с Сервера. В Сервере версии ниже 2.6 ролей нет.</translation>
    </message>
    <message>
        <source>A Server older than version 2.6 changes a password only together with the current one: the user changes it after signing in.</source>
        <translation>Сервер версии ниже 2.6 меняет пароль только вместе с текущим: пользователь меняет его сам после входа.</translation>
    </message>
    <!-- Enable / Disable Account on a selected account (backlog 149). -->
    <message>
        <source>Enable Account</source>
        <translation>Включить учётную запись</translation>
    </message>
    <message>
        <source>Disable Account</source>
        <translation>Отключить учётную запись</translation>
    </message>
    <message>
        <source>Enabling user {}</source>
        <translation>Включение пользователя {}</translation>
    </message>
    <message>
        <source>Disabling user {}</source>
        <translation>Отключение пользователя {}</translation>
    </message>
    <message>
        <source>Are you sure you want to delete {}?</source>
        <translation>Вы действительно хотите удалить {}?</translation>
    </message>
    <message>
        <source>Are you sure you want to delete {} items?</source>
        <translation>Вы действительно хотите удалить выбранные объекты ({})?</translation>
    </message>
    <message>
        <source>Creating &quot;{}&quot;</source>
        <translation>Создание «{}»</translation>
    </message>
    <message>
        <source>Return to saved page {}?</source>
        <translation>Вернуться к сохранённой странице {}?</translation>
    </message>
    <message>
        <source>Connection to server established. Login successful.</source>
        <translation>Соединение с сервером установлено. Вход выполнен.</translation>
    </message>
    <!-- profile/profile.cpp -->
    <message>
        <source>Page </source>
        <translation>Страница </translation>
    </message>
    <!-- modus/qt/modus_controller.cpp -->
    <message>
        <source>Built-in Modus diagram rendering is enabled and will be applied to subsequently opened diagrams. To disable, use the Settings menu.</source>
        <translation>Встроенная отрисовка схем Модус включена и будет применена для далее открытых схем. Для отключения функции используйте меню Настройки.</translation>
    </message>
    <message>
        <source>Built-in rendering</source>
        <translation>Встроенная отрисовка</translation>
    </message>
    <!-- app/client_application.cpp -->
    <message>
        <source>Failed to save the profile to the server; it is kept on this computer only</source>
        <translation>Не удалось сохранить профиль на сервере; он сохранён только на этом компьютере</translation>
    </message>
    <message>
        <source>Failed to save the profile to the server; it is kept on this computer only.

Try again? Choose No to continue without the server copy.</source>
        <translation>Не удалось сохранить профиль на сервере; он сохранён только на этом компьютере.

Повторить попытку? «Нет» — продолжить без копии на сервере.</translation>
    </message>
    <message>
        <source>Profile Save</source>
        <translation>Сохранение профиля</translation>
    </message>
    <message>
        <source>The specified username is already in use by another session. Disconnect the open session and continue?</source>
        <translation>Указанное имя пользователя уже используется другой сессией. Разорвать открытую сессию и продолжить?</translation>
    </message>
    <message>
        <source>To disable automatic login, hold Ctrl when launching the application.</source>
        <translation>Чтобы отключить автоматический вход, удерживайте Ctrl при запуске приложения.</translation>
    </message>
    <message>
        <source>To disable automatic login, hold Option (⌥) when launching the application.</source>
        <translation>Чтобы отключить автоматический вход, удерживайте Option (⌥) при запуске приложения.</translation>
    </message>
    <message>
        <source>Disconnecting from server...</source>
        <translation>Отключение от сервера...</translation>
    </message>
    <!-- export/configuration/configuration_transfer_commands.cpp -->
    <message>
        <source>Export Configuration</source>
        <translation>Экспорт конфигурации</translation>
    </message>
    <message>
        <source>Import Configuration</source>
        <translation>Импорт конфигурации</translation>
    </message>
    <message>
        <source>{} matches the current configuration. There is nothing to import.</source>
        <translation>{} совпадает с текущей конфигурацией. Импортировать нечего.</translation>
    </message>
    <message>
        <source>{}: {} to add, {} to change, {} to delete, {} reference changes.</source>
        <translation>{}: добавить {}, изменить {}, удалить {}, изменений ссылок {}.</translation>
    </message>
    <message>
        <source>The configuration has changed since {} was exported. Importing it would overwrite those changes.</source>
        <translation>Конфигурация изменилась после экспорта {}. Импорт перезапишет эти изменения.</translation>
    </message>
    <message>
        <source>{} cannot be imported: {}</source>
        <translation>{} нельзя импортировать: {}</translation>
    </message>
    <message>
        <source>…and {} more.</source>
        <translation>…и ещё {}.</translation>
    </message>
    <message>
        <source>The configuration could not be exported: {}</source>
        <translation>Не удалось экспортировать конфигурацию: {}</translation>
    </message>
    <message>
        <source>Failed to write file.</source>
        <translation>Не удалось записать файл.</translation>
    </message>
    <message>
        <source>The configuration was exported to {}.</source>
        <translation>Конфигурация экспортирована в {}.</translation>
    </message>
    <message>
        <source>Check it anyway?</source>
        <translation>Проверить всё равно?</translation>
    </message>
    <message>
        <source>Imported: {} added, {} changed, {} deleted.</source>
        <translation>Импортировано: добавлено {}, изменено {}, удалено {}.</translation>
    </message>
    <message>
        <source>Failed to open file.</source>
        <translation>Не удалось открыть файл.</translation>
    </message>
    <message>
        <source>Import</source>
        <translation>Импорт</translation>
    </message>
    <message>
        <source>Apply changes?</source>
        <translation>Применить изменения?</translation>
    </message>
    <!-- portfolio/portfolio_manager.cpp -->
    <!-- (Portfolio already defined above) -->
    <!-- aui/models/property_tree_model.cpp -->
    <message>
        <source>Parameter</source>
        <translation>Параметр</translation>
    </message>
    <!-- configuration/objects/object_tree_model.cpp -->
    <!-- (Name and Value already defined) -->
    <message>
        <source>Browse Name</source>
        <translation>Обозначение</translation>
    </message>
    <message>
        <source>Name</source>
        <translation>Имя</translation>
    </message>
    <!-- modules/debugger/debugger_module.cpp -->
    <message>
        <source>Debugger</source>
        <translation>Отладчик</translation>
    </message>
    <!-- modules/debugger/qt/debugger_qt.cpp: the debugger window's only tab. -->
    <message>
        <source>Requests</source>
        <translation>Запросы</translation>
    </message>
    <message>
        <source>Debug information copied to clipboard.</source>
        <translation>Отладочная информация скопирована в буфер обмена.</translation>
    </message>
    <!-- modules/table/table_model.cpp -->
    <message>
        <source>Enter expression</source>
        <translation>Введите выражение</translation>
    </message>
    <message>
        <source>Invalid expression.</source>
        <translation>Некорректное выражение.</translation>
    </message>
    <!-- modules/table/table_view.cpp -->
    <message>
        <source>Change Time</source>
        <translation>Время изменения</translation>
    </message>
    <message>
        <source>Event</source>
        <translation>Событие</translation>
    </message>
    <!-- modules/write/write_model.cpp -->
    <message>
        <source>Preparing to control...</source>
        <translation>Подготовка к управлению...</translation>
    </message>
    <message>
        <source>Two-stage control is not available for this object: its device cannot select a command. Nothing was sent to the device. Ask the engineer who configures the project to turn off two-stage control for this object.</source>
        <translation>Двухэтапное управление для этого объекта недоступно: его устройство не поддерживает выбор команды. На устройство ничего не отправлено. Обратитесь к инженеру, настраивающему проект, чтобы отключить двухэтапное управление для этого объекта.</translation>
    </message>
    <message>
        <source>Preparation for control failed</source>
        <translation>Подготовка к управлению не выполнена</translation>
    </message>
    <message>
        <source>The command was not executed.</source>
        <translation>Команда не выполнена.</translation>
    </message>
    <message>
        <source>Release of selection</source>
        <translation>Отмена выбора</translation>
    </message>
    <message>
        <source>The device may stay selected until its own selection timeout expires.</source>
        <translation>Устройство может оставаться в состоянии выбора до истечения собственного тайм-аута выбора.</translation>
    </message>
    <message>
        <source>A Server before 2.6 cannot release a selection</source>
        <translation>Сервер версии до 2.6 не может отменить выбор</translation>
    </message>
    <message>
        <source>The device stays selected until its own selection timeout expires.</source>
        <translation>Устройство остаётся в состоянии выбора до истечения собственного тайм-аута выбора.</translation>
    </message>
    <message>
        <source>Controlling...</source>
        <translation>Управление...</translation>
    </message>
    <!-- modules/watch/watch_view.cpp -->
    <message>
        <source>Save As</source>
        <translation>Сохранить как</translation>
    </message>
    <!-- modules/watch/watch_model.cpp -->
    <message>
        <source>Subscription interrupted. The device may have been deleted.</source>
        <translation>Подписка прервана. Устройство могло быть удалено.</translation>
    </message>
    <!-- modules/node_properties/node_property_model.cpp -->
    <message>
        <source>Attributes</source>
        <translation>Атрибуты</translation>
    </message>
    <!-- modules/transmission/transmission_view.cpp -->
    <message>
        <source>Address</source>
        <translation>Адрес</translation>
    </message>
    <!-- context menu models (modules/table, modules/sheet) -->
    <message>
        <source>Delete Row</source>
        <translation>Удалить строку</translation>
    </message>
    <message>
        <source>Move Up</source>
        <translation>Сместить вверх</translation>
    </message>
    <message>
        <source>Move Down</source>
        <translation>Сместить вниз</translation>
    </message>
    <message>
        <source>Sort</source>
        <translation>Упорядочить</translation>
    </message>
    <message>
        <source>Channel</source>
        <translation>Канал</translation>
    </message>
    <message>
        <source>Color...</source>
        <translation>Цвет...</translation>
    </message>
    <!-- modules/sheet: the menus of the row and column headings -->
    <message>
        <source>Insert 1 row above</source>
        <translation>Вставить строку выше</translation>
    </message>
    <message>
        <source>Insert 1 row below</source>
        <translation>Вставить строку ниже</translation>
    </message>
    <message>
        <source>Insert 1 column left</source>
        <translation>Вставить столбец слева</translation>
    </message>
    <message>
        <source>Insert 1 column right</source>
        <translation>Вставить столбец справа</translation>
    </message>
    <message>
        <source>Delete row</source>
        <translation>Удалить строку</translation>
    </message>
    <message>
        <source>Delete column</source>
        <translation>Удалить столбец</translation>
    </message>
    <message>
        <source>This is the last row of the table.</source>
        <translation>Это последняя строка таблицы.</translation>
    </message>
    <message>
        <source>This is the last column of the table.</source>
        <translation>Это последний столбец таблицы.</translation>
    </message>
    <message>
        <source>There is no room: the last row is not empty.</source>
        <translation>Нет места: последняя строка не пуста.</translation>
    </message>
    <message>
        <source>There is no room: the last column is not empty.</source>
        <translation>Нет места: последний столбец не пуст.</translation>
    </message>
    <message>
        <source>Delete row {}? Cells that will be lost: {}. This cannot be undone.</source>
        <translation>Удалить строку {}? Будет потеряно ячеек: {}. Отменить это нельзя.</translation>
    </message>
    <message>
        <source>Delete column {}? Cells that will be lost: {}. This cannot be undone.</source>
        <translation>Удалить столбец {}? Будет потеряно ячеек: {}. Отменить это нельзя.</translation>
    </message>
    <!-- Status strip: session pane (main_window/status_bar). -->
    <message>
        <source>Connected</source>
        <translation>Подключен</translation>
    </message>
    <message>
        <source>Disconnected</source>
        <translation>Отключен</translation>
    </message>
    <message>
        <source>No response</source>
        <translation>Нет отклика</translation>
    </message>
    <message>
        <source>Server: {} ms</source>
        <!-- {} is the round-trip time; std::format, so the brace pair must
             survive translation intact. -->
        <translation>Сервер: {} мс</translation>
    </message>
    <!-- Status strip: the events panel's severity filter, shown only while set
         (main_window/status_bar/event_status_provider.cpp). -->
    <message>
        <source>Panel filter: severity ≥ {}</source>
        <translation>Фильтр панели: важность ≥ {}</translation>
    </message>
    <!-- Workspace tab context menu (main_window/tab_popup_menu.h). Deliberately
         shorter than the Favourites menu's own "Добавить в избранное" — a tab
         context menu is read at a glance, so it keeps the short caption and
         therefore needs a source string of its own. -->
    <message>
        <source>To Favourites</source>
        <translation>В избранное</translation>
    </message>
    <!-- Page rename prompt (main_window/pages/page_commands.cpp). The dialog
         title is the act, not the verb; the Page menu's own ID_PAGE_RENAME
         command keeps the imperative "Переименовать" under "Rename". -->
    <message>
        <source>Rename Page</source>
        <translation>Переименование</translation>
    </message>
    <!-- Page with no windows in it (profile/page.cpp). -->
    <message>
        <source>(Empty)</source>
        <translation>(Пустой)</translation>
    </message>
    <!-- Property editor placeholder choices (properties/). Both are sentinels
         as well as labels: the property's SetText compares the edited text
         against the same call, so the two sides move together. -->
    <message>
        <source>&lt;None&gt;</source>
        <translation>&lt;Нет&gt;</translation>
    </message>
    <message>
        <source>&lt;Default&gt;</source>
        <translation>&lt;Стандартный&gt;</translation>
    </message>
    <!-- The colour palette (aui/color.cpp GetColorName; no-ops in aui/qt/translation_qt.cpp). -->
    <message>
        <source>Transparent</source>
        <translation>Прозрачный</translation>
    </message>
    <message>
        <source>Black</source>
        <translation>Чёрный</translation>
    </message>
    <message>
        <source>White</source>
        <translation>Белый</translation>
    </message>
    <message>
        <source>Red</source>
        <translation>Красный</translation>
    </message>
    <message>
        <source>Green</source>
        <translation>Зелёный</translation>
    </message>
    <message>
        <source>Blue</source>
        <translation>Синий</translation>
    </message>
    <message>
        <source>Yellow</source>
        <translation>Жёлтый</translation>
    </message>
    <message>
        <source>Cyan</source>
        <translation>Голубой</translation>
    </message>
    <message>
        <source>Teal</source>
        <translation>Бирюзовый</translation>
    </message>
    <message>
        <source>Violet</source>
        <translation>Фиолетовый</translation>
    </message>
    <message>
        <source>Olive</source>
        <translation>Оливковый</translation>
    </message>
    <message>
        <source>Purple</source>
        <translation>Пурпурный</translation>
    </message>
    <message>
        <source>Indigo</source>
        <translation>Индиго</translation>
    </message>
    <message>
        <source>Slate</source>
        <translation>Серо-синий</translation>
    </message>
    <message>
        <source>Crimson</source>
        <translation>Малиновый</translation>
    </message>
    <!-- Device runtime state in the object tree (services/device_state_notifier.cpp).
         "Disabled" is already translated above, for the device property. -->
    <message>
        <source>Offline</source>
        <translation>Нет связи</translation>
    </message>
    <message>
        <source>Online</source>
        <translation>Есть связь</translation>
    </message>
    <!-- Everything from here to the end of this context is looked up by the
         client's `Translate()` — from client/services/core_ui_text.cpp's
         tables, which core reaches through its text providers — and that
         looks up with the
         EMPTY context, deliberately (aui/qt/translation_qt.cpp says
         why). So these entries MUST stay in this context. They sat under
         <name>WriteDialog</name> until 2026-08-22, where nothing could read
         them: the translations were present and correct, and every one of them
         still rendered its English source inside the Russian UI — the object
         table's status column was the visible symptom (task 376). A
         regeneration that files them under the class that happens to display
         them reintroduces the bug silently and invisibly, so
         `TranslatedUiTextResolvesToRussian` in the screenshot generator pins
         one string from each of the three groups below. -->
    <!-- Status-code descriptions (client/services/core_ui_text.cpp, marked
         QT_TRANSLATE_NOOP with the empty context). Core carries only the
         symbolic names; the client's table is the one place status codes are
         worded, and its English is the lookup key for these entries. -->
    <message>
        <source>Operation completed successfully</source>
        <translation>Операция выполнена успешно</translation>
    </message>
    <message>
        <source>Operation in progress</source>
        <translation>Операция выполняется</translation>
    </message>
    <message>
        <source>The lock was not changed</source>
        <translation>Блокировка не была изменена</translation>
    </message>
    <message>
        <source>Wrong user name or password</source>
        <translation>Неверное имя пользователя или пароль</translation>
    </message>
    <message>
        <source>A session for this user is already open</source>
        <translation>Сессия данного пользователя уже установлена</translation>
    </message>
    <message>
        <source>Protocol version is not supported</source>
        <translation>Версия протокола не поддерживается</translation>
    </message>
    <message>
        <source>Another command is already running</source>
        <translation>В данный момент выполняется другая команда</translation>
    </message>
    <message>
        <source>Wrong node identifier</source>
        <translation>Неправильный идентификатор узла</translation>
    </message>
    <message>
        <source>Wrong device identifier</source>
        <translation>Неправильный идентификатор устройства</translation>
    </message>
    <message>
        <source>Not connected</source>
        <translation>Соединение не установлено</translation>
    </message>
    <message>
        <source>Session closed because this user connected again</source>
        <translation>Сессия разорвана из-за повторного подключения данного пользователя</translation>
    </message>
    <message>
        <source>Operation aborted after the wait timed out</source>
        <translation>Операция прервана по истечении времени ожидания</translation>
    </message>
    <message>
        <source>Cannot delete the object because dependent objects exist</source>
        <translation>Невозможно удалить объект из-за наличия зависимых объектов</translation>
    </message>
    <message>
        <source>Session closed because the server stopped</source>
        <translation>Сессия разорвана из-за остановки сервера</translation>
    </message>
    <message>
        <source>The command is not supported by this object</source>
        <translation>Команда не поддерживается данным объектом</translation>
    </message>
    <message>
        <source>Cannot delete a user from a session that user opened</source>
        <translation>Невозможно удалить пользователя из открытой им сессии</translation>
    </message>
    <message>
        <source>An object with this identifier already exists</source>
        <translation>Объект с таким идентификатором уже существует</translation>
    </message>
    <message>
        <source>File version is not supported</source>
        <translation>Версия файла не поддерживается</translation>
    </message>
    <message>
        <source>Wrong object type</source>
        <translation>Неправильный тип объекта</translation>
    </message>
    <message>
        <source>Wrong parent object identifier</source>
        <translation>Неправильный идентификатор родительского объекта</translation>
    </message>
    <message>
        <source>Not logged on</source>
        <translation>Авторизация не выполнена</translation>
    </message>
    <message>
        <source>Wrong subscription number</source>
        <translation>Неправильный номер подписки</translation>
    </message>
    <message>
        <source>Wrong index</source>
        <translation>Неправильный индекс</translation>
    </message>
    <message>
        <source>Wrong IEC 60870-5 ASDU type</source>
        <translation>Неправильный тип ASDU протокола МЭК-60870</translation>
    </message>
    <message>
        <source>Wrong IEC 60870-5 cause of transmission</source>
        <translation>Неправильная причина передачи протокола МЭК-60870</translation>
    </message>
    <message>
        <source>Wrong IEC 60870-5 device address</source>
        <translation>Неправильный адрес устройства протокола МЭК-60870</translation>
    </message>
    <message>
        <source>Wrong IEC 60870-5 information object address</source>
        <translation>Неправильный адрес объекта протокола МЭК-60870</translation>
    </message>
    <message>
        <source>IEC 60870-5 protocol error</source>
        <translation>Ошибка протокола МЭК-60870</translation>
    </message>
    <message>
        <source>Wrong command arguments</source>
        <translation>Неправильные аргументы команды</translation>
    </message>
    <message>
        <source>Cannot convert the string to a value of this type</source>
        <translation>Невозможно преобразовать строку в значение данного типа</translation>
    </message>
    <message>
        <source>String is too long</source>
        <translation>Слишком длинная строка</translation>
    </message>
    <message>
        <source>Wrong object attribute</source>
        <translation>Неправильный атрибут объекта</translation>
    </message>
    <message>
        <source>Wrong reference type</source>
        <translation>Неправильный тип ссылки</translation>
    </message>
    <message>
        <source>Wrong node class</source>
        <translation>Неправильный класс узла</translation>
    </message>
    <message>
        <source>Wrong attribute</source>
        <translation>Неправильный атрибут</translation>
    </message>
    <message>
        <source>Wrong reference target</source>
        <translation>Неправильная цель ссылки</translation>
    </message>
    <message>
        <source>IEC 61850 protocol error</source>
        <translation>Ошибка протокола МЭК-61850</translation>
    </message>
    <message>
        <source>The request is empty</source>
        <translation>Запрос пуст</translation>
    </message>
    <message>
        <source>Name not found</source>
        <translation>Имя не найдено</translation>
    </message>
    <message>
        <source>Wrong monitored item number</source>
        <translation>Неправильный номер элемента мониторинга</translation>
    </message>
    <message>
        <source>The requested message is no longer available</source>
        <translation>Запрошенное сообщение больше недоступно</translation>
    </message>
    <message>
        <source>Invalid client application signature</source>
        <translation>Неверная подпись приложения клиента</translation>
    </message>
    <message>
        <source>Too many operations in the request</source>
        <translation>Слишком много операций в запросе</translation>
    </message>
    <message>
        <source>Too many monitored items in the request</source>
        <translation>Слишком много элементов мониторинга в запросе</translation>
    </message>
    <message>
        <source>Unknown message sequence number</source>
        <translation>Неизвестный порядковый номер сообщения</translation>
    </message>
    <message>
        <source>The browse continuation point limit is exhausted</source>
        <translation>Исчерпан лимит точек продолжения просмотра</translation>
    </message>
    <message>
        <source>Wrong TimestampsToReturn value</source>
        <translation>Неправильное значение TimestampsToReturn</translation>
    </message>
    <message>
        <source>Unknown view identifier</source>
        <translation>Неизвестный идентификатор представления</translation>
    </message>
    <message>
        <source>Invalid history request parameters</source>
        <translation>Недопустимые параметры запроса истории</translation>
    </message>
    <message>
        <source>The session has no subscriptions</source>
        <translation>Для сессии нет подписок</translation>
    </message>
    <message>
        <source>Not enough rights to perform the operation</source>
        <translation>Недостаточно прав для выполнения операции</translation>
    </message>
    <message>
        <source>Operation is not supported</source>
        <translation>Операция не поддерживается</translation>
    </message>
    <message>
        <source>The license has expired</source>
        <translation>Срок действия лицензии истёк</translation>
    </message>
    <message>
        <source>No value received from the data source yet</source>
        <translation>Значение от источника данных ещё не получено</translation>
    </message>
    <message>
        <source>The value is out of range and will not be stored</source>
        <translation>Значение недопустимо и не будет сохранено</translation>
    </message>
    <message>
        <source>The value cannot be written</source>
        <translation>Значение недоступно для записи</translation>
    </message>
    <message>
        <source>The response is too large to send</source>
        <translation>Ответ слишком велик для передачи</translation>
    </message>
    <message>
        <source>The object is not in a state that allows this operation</source>
        <translation>Состояние объекта не допускает эту операцию</translation>
    </message>
    <message>
        <source>The value cannot be read</source>
        <translation>Значение недоступно для чтения</translation>
    </message>
    <message>
        <source>The server presented a certificate this computer has not trusted before.

{}
SHA-256 fingerprint:
{}

Compare the fingerprint with the one the server&apos;s operator publishes. Trust this certificate and connect?</source>
        <translation>Сервер предъявил сертификат, которому этот компьютер ещё не доверял.

{}
Отпечаток SHA-256:
{}

Сравните отпечаток с опубликованным администратором сервера. Доверять этому сертификату и подключиться?</translation>
    </message>
    <message>
        <source>WARNING: the server at this address presented a DIFFERENT certificate from the one this computer trusted before. Someone intercepting the connection would look exactly like this.

{}
SHA-256 fingerprint:
{}

Trust the new certificate only if the server&apos;s operator confirms that it was replaced. Trust it and connect?</source>
        <translation>ВНИМАНИЕ: сервер по этому адресу предъявил ДРУГОЙ сертификат, не тот, которому этот компьютер доверял раньше. Именно так выглядел бы перехват соединения.

{}
Отпечаток SHA-256:
{}

Доверяйте новому сертификату, только если администратор сервера подтвердил его замену. Доверять ему и подключиться?</translation>
    </message>
    <message>
        <source>The server has reached its maximum number of sessions</source>
        <translation>Сервер достиг предельного числа сеансов</translation>
    </message>
    <message>
        <source>The server has reached its maximum number of subscriptions</source>
        <translation>Сервер достиг предельного числа подписок</translation>
    </message>
    <message>
        <source>Too many update requests are queued on the server</source>
        <translation>На сервере слишком много запросов обновлений в очереди</translation>
    </message>
    <message>
        <source>The server certificate was not issued for this address</source>
        <translation>Сертификат сервера выдан не для этого адреса</translation>
    </message>
    <message>
        <source>The server certificate was issued for another application</source>
        <translation>Сертификат сервера выдан другому приложению</translation>
    </message>
    <message>
        <source>The server certificate is not trusted</source>
        <translation>Сертификат сервера не является доверенным</translation>
    </message>
    <message>
        <source>The certificate is invalid</source>
        <translation>Недопустимый сертификат</translation>
    </message>
    <message>
        <source>The certificate has expired or is not yet valid</source>
        <translation>Срок действия сертификата истёк или ещё не начался</translation>
    </message>
    <message>
        <source>The server requires a secure connection</source>
        <translation>Сервер требует защищённого соединения</translation>
    </message>
    <message>
        <source>The server cannot change the user of a session</source>
        <translation>Сервер не поддерживает смену пользователя сеанса</translation>
    </message>
    <message>
        <source>An item of this name already exists here</source>
        <translation>Элемент с таким именем здесь уже есть</translation>
    </message>
    <message>
        <source>The index range is not valid</source>
        <translation>Неправильный диапазон индексов</translation>
    </message>
    <message>
        <source>There is no data in the index range</source>
        <translation>В диапазоне индексов нет данных</translation>
    </message>
    <message>
        <source>The value does not match the index range</source>
        <translation>Значение не соответствует диапазону индексов</translation>
    </message>
    <message>
        <source>This filter cannot be used here</source>
        <translation>Этот фильтр здесь неприменим</translation>
    </message>
    <message>
        <source>The deadband is not valid</source>
        <translation>Неправильная зона нечувствительности</translation>
    </message>
    <message>
        <source>This kind of write is not supported</source>
        <translation>Такая запись не поддерживается</translation>
    </message>
    <message>
        <source>The device reports the value as bad</source>
        <translation>Устройство сообщает о недостоверном значении</translation>
    </message>
    <message>
        <source>The signal or its device is misconfigured</source>
        <translation>Ошибка конфигурации сигнала или устройства</translation>
    </message>
    <message>
        <source>The link to the data source is down</source>
        <translation>Нет связи с источником данных</translation>
    </message>
    <!-- Data-quality flags, rendered as a space-separated run
         (client/services/core_ui_text.cpp). Kept abbreviated exactly as before: the
         strip sits in a narrow grid cell. -->
    <message>
        <source>Bad quality</source>
        <translation>Недост</translation>
    </message>
    <message>
        <source>Backup</source>
        <translation>Резерв</translation>
    </message>
    <message>
        <source>No link</source>
        <translation>НетСвязи</translation>
    </message>
    <message>
        <source>Manual</source>
        <translation>Ручной</translation>
    </message>
    <message>
        <source>Misconfigured</source>
        <translation>НеСконф</translation>
    </message>
    <message>
        <source>Simulated</source>
        <translation>Эмулирован</translation>
    </message>
    <message>
        <source>Sporadic</source>
        <translation>Спорадика</translation>
    </message>
    <message>
        <source>Stale</source>
        <translation>Устарел</translation>
    </message>
    <message>
        <source>Failed</source>
        <translation>Ошибка</translation>
    </message>
    <!-- What the letters before a value mean, in its tooltip
         (client/ui/common/client_utils.cpp). -->
    <message>
        <source>Connection failure</source>
        <translation>Ошибка подключения</translation>
    </message>
    <message>
        <source>Configuration error</source>
        <translation>Ошибка конфигурации</translation>
    </message>
    <message>
        <source>No connection to the device</source>
        <translation>Нет связи с устройством</translation>
    </message>
    <message>
        <source>Entered manually</source>
        <translation>Ручной ввод</translation>
    </message>
    <message>
        <source>From the backup channel</source>
        <translation>Резервный канал</translation>
    </message>
    <message>
        <source>Blocked</source>
        <translation>Блокировка</translation>
    </message>
    <message>
        <source>Stale value</source>
        <translation>Устаревшее значение</translation>
    </message>
    <message>
        <source>Limit violation</source>
        <translation>Выход за уставку</translation>
    </message>
    <!-- Boolean value labels (client/services/core_ui_text.cpp, reached as
         Variant::TrueLabel/FalseLabel). -->
    <message>
        <source>Yes</source>
        <translation>Да</translation>
    </message>
    <message>
        <source>No</source>
        <translation>Нет</translation>
    </message>
    <!-- modules/graph/graph_component.cpp
         The graph's own View, Setup and Edit menus. Registered together in
         RegisterGraphCommandActions(); a `short_title_` is the compact
         label the toolbar uses, which is why several come in pairs. -->
    <message>
        <source>Legend</source>
        <translation>Легенда</translation>
    </message>
    <message>
        <source>Dots</source>
        <translation>Точки</translation>
    </message>
    <message>
        <source>Steps</source>
        <translation>Ступенчато</translation>
    </message>
    <message>
        <source>Scroll Bar</source>
        <translation>Полоса прокрутки</translation>
    </message>
    <message>
        <source>Scroll to Now</source>
        <translation>Прокрутить к текущему времени</translation>
    </message>
    <message>
        <source>Now</source>
        <translation>Сейчас</translation>
    </message>
    <message>
        <source>Line Color...</source>
        <translation>Цвет линии...</translation>
    </message>
    <message>
        <source>Color</source>
        <translation>Цвет</translation>
    </message>
    <message>
        <source>Graph Setup...</source>
        <translation>Настройка графика...</translation>
    </message>
    <message>
        <source>Setup</source>
        <translation>Настройка</translation>
    </message>
    <message>
        <source>Background Color...</source>
        <translation>Цвет фона...</translation>
    </message>
    <message>
        <source>Background</source>
        <translation>Фон</translation>
    </message>
    <message>
        <source>Add Pane</source>
        <translation>Добавить область</translation>
    </message>
    <message>
        <source>Delete Pane</source>
        <translation>Удалить область</translation>
    </message>
    <!-- main_window/activity_bar_qt.cpp
         The activity rail. `open in another window` is a tooltip suffix, joined
         to the page label with an em dash, so it is lower-case and
         continues that sentence rather than starting one. -->
    <message>
        <source>New page</source>
        <translation>Новая страница</translation>
    </message>
    <message>
        <source>open in another window</source>
        <translation>открыта в другом окне</translation>
    </message>
    <!-- main_window/main_window_module.cpp
         `Speech` toggles Profile::speech_enabled — spoken event announcements,
         named the way its sibling options are rather than by the noun. -->
    <message>
        <source>Speech</source>
        <translation>Речевое оповещение</translation>
    </message>
    <!-- main_window/event_dispatcher.cpp
         What `Speech` actually says, once, as the unacknowledged-events edge
         rises. Kept to a short phrase: it is spoken over whatever the operator
         is doing, and SAPI interrupts itself on the next one. -->
    <message>
        <source>Unacknowledged alarm</source>
        <translation>Неквитированное событие</translation>
    </message>
    <message>
        <source>Restart the application to apply the new language now?</source>
        <translation>Перезапустить приложение, чтобы применить новый язык?</translation>
    </message>
    <!-- main_window/main_window_qt.cpp
         The page context menu's icon submenu. -->
    <message>
        <source>Icon</source>
        <translation>Значок</translation>
    </message>
    <!-- modules/node_table/node_table_menu_model.cpp
         A Sort-by key, alongside `None` and `Channel`. -->
    <message>
        <source>Alias</source>
        <translation>Псевдоним</translation>
    </message>
    <!-- modules/filesystem/filesystem_commands.cpp
         Distinct from `Failed to download file from server.` above: this one
         reports that the downloaded file is not on disk afterwards. -->
    <message>
        <source>Failed to download file.</source>
        <translation>Не удалось загрузить файл.</translation>
    </message>
    <!-- modules/favorites/favourites_add_url.cpp
         The scheme check behind Add Web Page. The quoted schemes are literal
         and stay in both languages. -->
    <message>
        <source>A valid URL must start with "http://" or "https://".</source>
        <translation>URL должен начинаться с "http://" или "https://".</translation>
    </message>
    <!-- modules/settings — the Settings surface (the preferences overlay that
         replaced the modal SettingsDialog on 2026-08-28). The row TITLES are
         the commands' own and are translated with those commands elsewhere in
         this context; what is new here is everything the menu model could not
         carry: the category headings, the storage-scope names, the sentence
         under each row, and the panel's own chrome. -->
    <message>
        <source>Search settings</source>
        <translation>Поиск настроек</translation>
    </message>
    <!-- The event journal's message search box (filter bar): placeholder and
         tooltip. -->
    <message>
        <source>Search…</source>
        <translation>Поиск…</translation>
    </message>
    <message>
        <source>Search messages</source>
        <translation>Поиск по сообщениям</translation>
    </message>
    <!-- The event journal's statistics (events/event_statistics.h). -->
    <message>
        <source>Statistics…</source>
        <translation>Статистика…</translation>
    </message>
    <message>
        <source>Event Statistics</source>
        <translation>Статистика событий</translation>
    </message>
    <message>
        <source>Routine</source>
        <translation>Обычные</translation>
    </message>
    <message>
        <source>Total</source>
        <translation>Всего</translation>
    </message>
    <message>
        <source>Close Settings</source>
        <translation>Закрыть настройки</translation>
    </message>
    <message>
        <source>Settings: %1 · Actions: %2</source>
        <translation>Настроек: %1 · Действий: %2</translation>
    </message>
    <!-- The row chrome (backlog 1012): the `Modified` badge and filter, the
         row's ⋯ menu, and the empty-list sentences. Worded as the web panel's
         settings.json words them, so the two realms share the vocabulary. -->
    <message>
        <source>Modified</source>
        <translation>Изменено</translation>
    </message>
    <message>
        <source>Show modified settings only</source>
        <translation>Показывать только изменённые настройки</translation>
    </message>
    <message>
        <source>Differs from its default.</source>
        <translation>Отличается от значения по умолчанию.</translation>
    </message>
    <message>
        <source>No setting differs from its default.</source>
        <translation>Ни одна настройка не отличается от значения по умолчанию.</translation>
    </message>
    <message>
        <source>No setting matches this search.</source>
        <translation>Нет настроек, соответствующих поиску.</translation>
    </message>
    <message>
        <source>Setting actions</source>
        <translation>Действия с настройкой</translation>
    </message>
    <message>
        <source>Reset to default</source>
        <translation>Сбросить по умолчанию</translation>
    </message>
    <message>
        <source>Already at its default</source>
        <translation>Уже имеет значение по умолчанию</translation>
    </message>
    <message>
        <source>Copy setting ID</source>
        <translation>Копировать идентификатор настройки</translation>
    </message>
    <!-- Category headings. `Appearance` and `Control` are already in this
         context, from the command titles they are named after. -->
    <message>
        <source>Events &amp; alarms</source>
        <translation>События и аварии</translation>
    </message>
    <message>
        <source>Workspace</source>
        <translation>Рабочая область</translation>
    </message>
    <message>
        <source>Displays</source>
        <translation>Мнемосхемы</translation>
    </message>
    <!-- Storage scopes: the chip on each row and the tabs above the list.
         Named from the operator's side of the question — "will this follow
         me?" — rather than after the store that answers it. -->
    <message>
        <source>This client</source>
        <translation>Этот клиент</translation>
    </message>
    <message>
        <source>Profile</source>
        <translation>Профиль</translation>
    </message>
    <message>
        <source>This window</source>
        <translation>Это окно</translation>
    </message>
    <message>
        <source>This session</source>
        <translation>Этот сеанс</translation>
    </message>
    <message>
        <source>Action</source>
        <translation>Действие</translation>
    </message>
    <message>
        <source>Where this value is stored, and so what it follows.</source>
        <translation>Где хранится это значение — и, соответственно, за чем оно следует.</translation>
    </message>
    <!-- The sentence under each row. Every row carries one: a preference whose
         effect cannot be stated in a sentence is one the operator cannot make
         a decision about. -->
    <message>
        <source>Language of the operator interface. Stored on this computer, so it does not follow the account to another workstation.</source>
        <translation>Язык интерфейса оператора. Хранится на этом компьютере, поэтому не переносится вместе с учётной записью на другое рабочее место.</translation>
    </message>
    <message>
        <source>Follow system, Dark, Light or High contrast. The choice applies live and in full. Alarm severity, data quality and switchgear state keep their meaning and hue in every scheme, only lightened or darkened to stay legible on its background, and never take the system accent colour: those are safety signals, not styling.</source>
        <translation>Как в системе, Тёмная, Светлая или Высококонтрастная. Выбор применяется сразу и полностью. Цвета важности тревог, качества данных и состояния коммутационных аппаратов сохраняют смысл и оттенок в любой схеме — меняется только яркость, чтобы они читались на своём фоне, — и никогда не берут системный акцентный цвет: это функциональная сигнализация, а не оформление.</translation>
    </message>
    <message>
        <source>The platform style controls are drawn with. The colour scheme layers over it rather than replacing it, which is why the two are separate settings.</source>
        <translation>Стиль платформы, которым отрисовываются элементы управления. Цветовая схема накладывается поверх него, а не заменяет его — поэтому это две отдельные настройки.</translation>
    </message>
    <message>
        <source>Sound a tone when an alarm needs attention. On Windows the tone repeats while an unacknowledged critical alarm stands or more than ten alarms are unacknowledged, and stops as soon as neither holds; elsewhere it sounds once. It silences the tone only: the banner and the severity colours are ISA-18.2 signals and stay unconditional.</source>
        <translation>Подавать звуковой сигнал, когда тревога требует внимания. В Windows сигнал повторяется, пока есть неквитированная критическая тревога или неквитированных тревог больше десяти, и прекращается, как только ни то ни другое не выполняется; в других системах звучит один раз. Отключается только звук: баннер и цвета важности — сигналы по ISA-18.2 и выводятся всегда.</translation>
    </message>
    <message>
        <source>Raise the event view when an event arrives.</source>
        <translation>Открывать окно событий при поступлении события.</translation>
    </message>
    <message>
        <source>Close the event view once every event has been acknowledged.</source>
        <translation>Закрывать окно событий, когда все события квитированы.</translation>
    </message>
    <message>
        <source>Flash the window in the taskbar when an event arrives.</source>
        <translation>Мигать окном на панели задач при поступлении события.</translation>
    </message>
    <message>
        <source>Confirm before sending a control command. Applies until you sign out: confirmation is back on at every sign-in.</source>
        <translation>Запрашивать подтверждение перед отправкой команды управления. Действует до выхода из системы: при каждом входе подтверждение снова включено.</translation>
    </message>
    <message>
        <source>Report a successful control command back to the operator.</source>
        <translation>Сообщать оператору об успешном выполнении команды управления.</translation>
    </message>
    <message>
        <source>Show the status strip in this window.</source>
        <translation>Показывать строку состояния в этом окне.</translation>
    </message>
    <message>
        <source>Always Show the Inspector</source>
        <translation>Всегда показывать инспектор</translation>
    </message>
    <message>
        <source>Keep the Inspector on screen with nothing selected. When off, it appears once a tag, a device or a row in the open window is selected.</source>
        <translation>Держать инспектор на экране, даже когда ничего не выделено. Если выключено, он появляется, когда выделен тег, устройство или строка в открытом окне.</translation>
    </message>
    <message>
        <source>Draw the Modus topology layer over the display.</source>
        <translation>Отображать слой топологии Modus поверх мнемосхемы.</translation>
    </message>
    <message>
        <source>Render Modus displays with the runtime renderer instead of the ActiveX control.</source>
        <translation>Отображать мнемосхемы Modus встроенным модулем отображения вместо элемента ActiveX.</translation>
    </message>
    <message>
        <source>Open the folder displays are stored in. An action, not a preference — which is why the preferences dialog dropped it, since a command drawn as a checkbox would misreport it. A full-window surface has room to keep it beside the two switches it belongs with.</source>
        <translation>Открыть папку, в которой хранятся мнемосхемы. Это действие, а не настройка — поэтому окно настроек его не показывало: команда, нарисованная флажком, вводила бы в заблуждение. На полноэкранной странице для неё есть место рядом с двумя переключателями, к которым она относится.</translation>
    </message>
</context>
<context>
    <name>AboutDialog</name>
    <message>
        <location filename="../../modules/about/qt/about_dialog.ui" line="14"/>
        <source>About</source>
        <translation>О программе</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.ui" line="84"/>
        <source>OK</source>
        <translation>ОК</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp" line="22"/>
        <source>Version %1</source>
        <translation>Версия %1</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp" line="23"/>
        <source>Telecontrol, Ltd.</source>
        <translation>ООО «Телеконтроль»</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>Build</source>
        <translation>Сборка</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>Runtime</source>
        <translation>Среда</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>Server</source>
        <translation>Сервер</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>Connection</source>
        <translation>Соединение</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>Signed in</source>
        <translation>Вход выполнен</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>not recorded</source>
        <translation>не записана</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>connected</source>
        <translation>подключено</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>not connected</source>
        <translation>нет подключения</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>anonymous</source>
        <translation>анонимно</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>Copy details</source>
        <translation>Скопировать сведения</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>Copied</source>
        <translation>Скопировано</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>© %1 &lt;a href=&quot;https://%2&quot;&gt;%3&lt;/a&gt;</source>
        <translation>© %1 &lt;a href=&quot;https://%2&quot;&gt;%3&lt;/a&gt;</translation>
    </message>
    <message>
        <location filename="../../modules/about/qt/about_dialog.cpp"/>
        <source>GPL-3.0 — see LICENSE beside the program</source>
        <translation>GPL-3.0 — см. файл LICENSE рядом с программой</translation>
    </message>
</context>
<context>
    <name>AddFavouritesDialog</name>
        <!-- Accept button: names the action, not the assent
             (docs/ux/dialogs.md §3). -->
    <message>
        <source>Add</source>
        <translation>Добавить</translation>
    </message>
    <message>
        <location filename="../../modules/favourites/qt/add_favourites_dialog.cpp" line="21"/>
        <source>(No Folder)</source>
        <translation>(Нет группы)</translation>
    </message>
    <message>
        <location filename="../../modules/favourites/qt/add_favourites_dialog.ui" line="14"/>
        <source>Add to Favourites</source>
        <translation>Добавить в избранное</translation>
    </message>
    <message>
        <location filename="../../modules/favourites/qt/add_favourites_dialog.ui" line="25"/>
        <source>Name:</source>
        <translation>Имя:</translation>
    </message>
    <message>
        <location filename="../../modules/favourites/qt/add_favourites_dialog.ui" line="35"/>
        <source>Folder:</source>
        <translation>Группа:</translation>
    </message>
    <message>
        <location filename="../../modules/favourites/qt/add_favourites_dialog.ui" line="84"/>
        <source>OK</source>
        <translation>ОК</translation>
    </message>
    <message>
        <location filename="../../modules/favourites/qt/add_favourites_dialog.ui" line="91"/>
        <source>Cancel</source>
        <translation>Отмена</translation>
    </message>
</context>
<context>
    <name>ChangePasswordDialog</name>
    <message>
        <location filename="../../modules/change_password/qt/change_password_dialog.ui" line="14"/>
        <source>Change Password</source>
        <translation>Смена пароля</translation>
    </message>
    <message>
        <location filename="../../modules/change_password/qt/change_password_dialog.ui" line="25"/>
        <source>Current:</source>
        <translation>Текущий:</translation>
    </message>
    <message>
        <location filename="../../modules/change_password/qt/change_password_dialog.ui" line="39"/>
        <source>New:</source>
        <translation>Новый:</translation>
    </message>
    <message>
        <location filename="../../modules/change_password/qt/change_password_dialog.ui" line="53"/>
        <source>Repeat:</source>
        <translation>Повтор:</translation>
    </message>
    <message>
        <location filename="../../modules/change_password/qt/change_password_dialog.ui" line="99"/>
        <source>OK</source>
        <translation>ОК</translation>
    </message>
    <message>
        <location filename="../../modules/change_password/qt/change_password_dialog.ui" line="106"/>
        <source>Cancel</source>
        <translation>Отмена</translation>
    </message>
    <message>
        <location filename="../../modules/change_password/qt/change_password_dialog.cpp" line="38"/>
        <source>New and repeated password do not match.</source>
        <translation>Новый и повторенный пароль не совпадают.</translation>
    </message>
</context>
<context>
    <name>CreateServiceItemDialog</name>
        <!-- Accept button: names the action, not the assent
             (docs/ux/dialogs.md §3). -->
    <message>
        <source>Create</source>
        <translation>Создать</translation>
    </message>
    <message>
        <location filename="../../modules/create_service_item/qt/create_service_item.ui" line="14"/>
        <source>Create Service Items</source>
        <translation>Создание сервисных объектов</translation>
    </message>
    <message>
        <location filename="../../modules/create_service_item/qt/create_service_item.ui" line="25"/>
        <source>Device:</source>
        <translation>Устройство:</translation>
    </message>
    <message>
        <location filename="../../modules/create_service_item/qt/create_service_item.ui" line="74"/>
        <source>OK</source>
        <translation>ОК</translation>
    </message>
    <message>
        <location filename="../../modules/create_service_item/qt/create_service_item.ui" line="81"/>
        <source>Cancel</source>
        <translation>Отмена</translation>
    </message>
</context>
<context>
    <name>CsvExportDialog</name>
        <!-- Accept button: names the action, not the assent
             (docs/ux/dialogs.md §3). -->
    <message>
        <source>Export</source>
        <translation>Экспортировать</translation>
    </message>
    <!-- The dialog's strings belong to this context: uic emits
         QCoreApplication::translate("CsvExportDialog", ...) for a .ui, and the
         QMessageBox calls in csv_export_dialog.cpp use tr(). They previously
         sat under the empty context as "vanished", so none of them shipped.
         The literal delimiter (",") and quote ("\"") combo items are
         deliberately absent: accept() parses them as single characters, so a
         translation would break the dialog. -->
    <message>
        <source>CSV parameters</source>
        <translation>Параметры CSV</translation>
    </message>
    <message>
        <source>Encoding:</source>
        <translation>Кодировка:</translation>
    </message>
    <message>
        <source>Delimiter:</source>
        <translation>Разделитель:</translation>
    </message>
    <message>
        <source>Quote:</source>
        <translation>Кавычки:</translation>
    </message>
    <message>
        <source>System</source>
        <translation>Системная</translation>
    </message>
    <message>
        <source>Unicode (UTF-8)</source>
        <translation>Юникод (UTF-8)</translation>
    </message>
    <message>
        <source>Tab</source>
        <translation>Табуляция</translation>
    </message>
    <message>
        <source>Space</source>
        <translation>Пробел</translation>
    </message>
    <message>
        <source>OK</source>
        <translation>ОК</translation>
    </message>
    <message>
        <source>Cancel</source>
        <translation>Отмена</translation>
    </message>
    <message>
        <source>Please enter a symbol for the delimiter or choose one from the drop-down list.</source>
        <translation>Пожалуйста, укажите одиночный символ разделителя или выберите из списка.</translation>
    </message>
    <message>
        <source>Please enter a symbol for the quote or choose one from the drop-down list.</source>
        <translation>Пожалуйста, укажите одиночный символ кавычки или выберите из списка.</translation>
    </message>
    <!-- modules/export/csv/qt/csv_export_dialog.ui (flood-group expansion) -->
    <message>
        <source>Expand grouped rows</source>
        <translation>Развернуть сгруппированные строки</translation>
    </message>
    <message>
        <source>Write one row per event. When the journal collapses repeated alarms during a flood, an unchecked box exports the collapsed rows as shown, with their counts.</source>
        <translation>Записывать по одной строке на событие. Когда журнал сворачивает повторяющиеся тревоги при их потоке, снятый флажок выгружает свёрнутые строки как показано, вместе со счётчиками.</translation>
    </message>
</context>
<context>
    <name>Dialog</name>
</context>
<context>
    <name>LimitDialog</name>
        <!-- Accept button: names the action, not the assent
             (docs/ux/dialogs.md §3). -->
    <message>
        <source>Apply</source>
        <translation>Применить</translation>
    </message>
    <message>
        <location filename="../../modules/limits/qt/limit_dialog.ui" line="33"/>
        <source>Critical Limits</source>
        <translation>Аварийные уставки</translation>
    </message>
    <message>
        <location filename="../../modules/limits/qt/limit_dialog.ui" line="41"/>
        <location filename="../../modules/limits/qt/limit_dialog.ui" line="82"/>
        <source>High:</source>
        <translation>Верхняя:</translation>
    </message>
    <message>
        <location filename="../../modules/limits/qt/limit_dialog.ui" line="55"/>
        <location filename="../../modules/limits/qt/limit_dialog.ui" line="89"/>
        <source>Low:</source>
        <translation>Нижняя:</translation>
    </message>
    <message>
        <location filename="../../modules/limits/qt/limit_dialog.ui" line="14"/>
        <location filename="../../modules/limits/qt/limit_dialog.ui" line="74"/>
        <source>Limits</source>
        <translation>Уставки</translation>
    </message>
    <message>
        <location filename="../../modules/limits/qt/limit_dialog.ui" line="145"/>
        <source>OK</source>
        <translation>ОК</translation>
    </message>
    <message>
        <location filename="../../modules/limits/qt/limit_dialog.ui" line="152"/>
        <source>Cancel</source>
        <translation>Отмена</translation>
    </message>
</context>
<context>
    <name>LoginDialog</name>
    <!-- modules/login/qt/login_dialog.{ui,cpp} — TLS client-authentication
         fields. "Закрытый ключ" is the standard Russian PKI term for a private
         key. The browse buttons' "…" is a glyph and is deliberately left
         untranslated (see ALLOWED_UNTRANSLATED in check_ui_translations.py). -->
    <!-- "Sign in" labels the accept button: the dialog names the action rather
         than the assent (docs/ux/dialogs.md §3). It used to be an in-content
         heading duplicating the window title, which the native title bar
         already carries. The subtitle below it went with that heading and is
         kept only so an older .qm does not lose the string. -->
    <message>
        <source>Sign in</source>
        <translation>Вход в систему</translation>
    </message>
    <message>
        <source>Telecontrol SCADA operator client</source>
        <translation>Клиент оператора Telecontrol SCADA</translation>
    </message>
    <message>
        <source>Connecting to: %1</source>
        <translation>Подключение к: %1</translation>
    </message>
    <message>
        <source>Security:</source>
        <translation>Безопасность:</translation>
    </message>
    <message>
        <source>Certificate:</source>
        <translation>Сертификат:</translation>
    </message>
    <message>
        <source>Private key:</source>
        <translation>Закрытый ключ:</translation>
    </message>
    <message>
        <source>Client certificate (.pem)</source>
        <translation>Сертификат клиента (.pem)</translation>
    </message>
    <message>
        <source>Client private key (.pem)</source>
        <translation>Закрытый ключ клиента (.pem)</translation>
    </message>
    <message>
        <source>Select client certificate</source>
        <translation>Выберите сертификат клиента</translation>
    </message>
    <message>
        <source>Select client private key</source>
        <translation>Выберите закрытый ключ клиента</translation>
    </message>
    <message>
        <source>PEM files (*.pem);;All files (*)</source>
        <translation>Файлы PEM (*.pem);;Все файлы (*)</translation>
    </message>
    <message>
        <location filename="../../modules/login/qt/login_dialog.ui" line="20"/>
        <source>Login</source>
        <translation>Вход в систему</translation>
    </message>
    <message>
        <location filename="../../modules/login/qt/login_dialog.ui" line="34"/>
        <source>User name:</source>
        <translation>Имя:</translation>
    </message>
    <message>
        <location filename="../../modules/login/qt/login_dialog.ui" line="51"/>
        <source>Password:</source>
        <translation>Пароль:</translation>
    </message>
    <message>
        <location filename="../../modules/login/qt/login_dialog.ui"/>
        <source>Sign in automatically next time</source>
        <translation>Входить автоматически в следующий раз</translation>
    </message>
    <message>
        <location filename="../../modules/login/qt/login_dialog.ui"/>
        <source>Security and certificates</source>
        <translation>Защита и сертификаты</translation>
    </message>
    <message>
        <location filename="../../modules/login/qt/login_dialog.ui" line="75"/>
        <source>Server:</source>
        <translation>Сервер:</translation>
    </message>
    <message>
        <location filename="../../modules/login/qt/login_dialog.ui"/>
        <source>Server address. Several addresses separated by commas name a redundant server set; the client connects to the one that is serving.</source>
        <translation>Адрес сервера. Несколько адресов через запятую задают резервированную группу серверов; клиент подключается к тому, который ведёт работу.</translation>
    </message>
    <message>
        <location filename="../../modules/login/qt/login_dialog.cpp" line="76"/>
        <source>You can remove the highlighted user from list by pressing Delete.</source>
        <translation>Отмеченного пользователя можно удалить из списка нажатием Delete.</translation>
    </message>
</context>
<context>
    <name>MultiCreateDialog</name>
        <!-- Accept button: names the action, not the assent
             (docs/ux/dialogs.md §3). -->
    <message>
        <source>Create</source>
        <translation>Создать</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="20"/>
        <source>Multiple Create</source>
        <translation>Создание серии объектов</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="31"/>
        <source>Type:</source>
        <translation>Тип:</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="53"/>
        <source>Discrete</source>
        <translation>ТС</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="63"/>
        <source>Analog</source>
        <translation>ТИТ</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="73"/>
        <source>Count:</source>
        <translation>Количество:</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="93"/>
        <source>Name prefix:</source>
        <translation>Префикс имени:</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="103"/>
        <source>Starting number:</source>
        <translation>Начальный номер:</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="120"/>
        <source>Device:</source>
        <translation>Устройство:</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="130"/>
        <source>Address prefix:</source>
        <translation>Префикс адреса:</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="140"/>
        <source>Starting address:</source>
        <translation>Начальный адрес:</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="189"/>
        <source>OK</source>
        <translation>ОК</translation>
    </message>
    <message>
        <location filename="../../modules/multi_create/qt/multi_create_dialog.ui" line="196"/>
        <source>Cancel</source>
        <translation>Отмена</translation>
    </message>
</context>
<context>
    <name>TimeRangeDialog</name>
    <message>
        <location filename="../../modules/time_range/qt/time_range_dialog.ui" line="20"/>
        <source>Time Range</source>
        <translation>Период</translation>
    </message>
    <message>
        <location filename="../../modules/time_range/qt/time_range_dialog.ui" line="31"/>
        <source>Date</source>
        <translation>Дата</translation>
    </message>
    <message>
        <location filename="../../modules/time_range/qt/time_range_dialog.ui" line="39"/>
        <location filename="../../modules/time_range/qt/time_range_dialog.ui" line="75"/>
        <source>Start:</source>
        <translation>Начало:</translation>
    </message>
    <message>
        <location filename="../../modules/time_range/qt/time_range_dialog.ui" line="49"/>
        <location filename="../../modules/time_range/qt/time_range_dialog.ui" line="85"/>
        <source>End:</source>
        <translation>Конец:</translation>
    </message>
    <message>
        <location filename="../../modules/time_range/qt/time_range_dialog.ui" line="64"/>
        <source>Time</source>
        <translation>Время</translation>
    </message>
    <message>
        <location filename="../../modules/time_range/qt/time_range_dialog.ui" line="132"/>
        <source>OK</source>
        <translation>ОК</translation>
    </message>
    <message>
        <location filename="../../modules/time_range/qt/time_range_dialog.ui" line="139"/>
        <source>Cancel</source>
        <translation>Отмена</translation>
    </message>
</context>
<context>
    <name>WriteDialog</name>
        <!-- Accept button: names the action, not the assent
             (docs/ux/dialogs.md §3). -->
    <message>
        <source>Write</source>
        <translation>Записать</translation>
    </message>
        <!-- Accept button: names the action, not the assent
             (docs/ux/dialogs.md §3). -->
    <message>
        <source>Execute</source>
        <translation>Выполнить</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/write_dialog.ui" line="20"/>
        <source>Write value</source>
        <translation>Запись значения</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/write_dialog.ui" line="44"/>
        <source>Current value:</source>
        <translation>Текущее значение:</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/write_dialog.ui" line="51"/>
        <source>New value:</source>
        <translation>Новое значение:</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/write_dialog.ui" line="86"/>
        <source>Lock:</source>
        <translation>Блокировка:</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/write_dialog.ui" line="96"/>
        <source>Condition:</source>
        <translation>Условие:</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/write_dialog.ui" line="156"/>
        <source>OK</source>
        <translation>ОК</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/write_dialog.ui" line="163"/>
        <source>Cancel</source>
        <translation>Отмена</translation>
    </message>
    <message>
        <source>The value is entered into the system by hand; no command is sent to the equipment.</source>
        <translation>Значение задаётся в системе вручную; команда на оборудование не передаётся.</translation>
    </message>
    <message>
        <source>Ignore values from the device</source>
        <translation>Не принимать значения от устройства</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/write_dialog.cpp" line="108"/>
        <source>Incorrect floating point value.</source>
        <translation>Указано некорректное значение с плавающей точкой.</translation>
    </message>
</context>
<context>
    <name>ControlReviewDialog</name>
    <message>
        <location filename="../../modules/write/qt/control_review_dialog.cpp" line="35"/>
        <source>Object:</source>
        <translation>Объект:</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/control_review_dialog.cpp" line="36"/>
        <source>Present:</source>
        <translation>Текущее значение:</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/control_review_dialog.cpp" line="43"/>
        <source>Command:</source>
        <translation>Команда:</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/control_review_dialog.cpp" line="44"/>
        <source>Operator:</source>
        <translation>Оператор:</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/control_review_dialog.cpp" line="45"/>
        <source>Time:</source>
        <translation>Время:</translation>
    </message>
    <message>
        <location filename="../../modules/write/qt/control_review_dialog.cpp" line="46"/>
        <source>Stage:</source>
        <translation>Этап:</translation>
    </message>
    <!-- Accept button: names the action, not the assent
         (docs/client/ux/dialogs.md §3). -->
    <message>
        <location filename="../../modules/write/qt/control_review_dialog.cpp" line="57"/>
        <source>Send command</source>
        <translation>Отправить команду</translation>
    </message>
</context>
<context>
    <name>ItemDelegate</name>
    <message>
        <location filename="../../aui/qt/item_delegate.cpp" line="107"/>
        <source>Loading...</source>
        <translation>Загрузка...</translation>
    </message>
</context>
<context>
    <name>MainWindow</name>
    <message>
        <location filename="../../main_window/main_window_qt.cpp" line="245"/>
        <source>%1 (Server: %2)</source>
        <translation>%1 (Сервер: %2)</translation>
    </message>
    <message>
        <location filename="../../main_window/main_window_qt.cpp" line="274"/>
        <source>Loading...</source>
        <translation>Загрузка...</translation>
    </message>
    <message>
        <location filename="../../main_window/main_window_qt.cpp" line="1644"/>
        <source>New view for %1</source>
        <translation>Новое окно для %1</translation>
    </message>
    <message>
        <location filename="../../main_window/main_window_qt.cpp" line="1660"/>
        <source>Empty</source>
        <translation>Пустое</translation>
    </message>
</context>
<context>
    <name>ViewManagerQtComponent</name>
    <message>
        <source>New view</source>
        <translation>Новое окно</translation>
    </message>
</context>
<context>
    <name>QObject</name>
    <message>
        <location filename="main.cpp" line="149"/>
        <source>Telecontrol SCADA Client</source>
        <translation>Клиент ОИК Телеконтроль</translation>
    </message>
</context>
<context>
    <name>TransportDialog</name>
    <message>
        <location filename="../../properties/transport/qt/transport_dialog.ui" line="14"/>
        <source>Transport</source>
        <translation>Транспорт</translation>
    </message>
    <message>
        <source>Type:</source>
        <translation>Тип:</translation>
    </message>
    <message>
        <source>Host:</source>
        <translation>Хост:</translation>
    </message>
    <message>
        <source>Port:</source>
        <translation>Порт:</translation>
    </message>
    <message>
        <source>Flow Control:</source>
        <translation>Управление потоком:</translation>
    </message>
    <message>
        <source>Stop Bits:</source>
        <translation>Стоповые биты:</translation>
    </message>
    <message>
        <source>Bit Count:</source>
        <translation>Биты данных:</translation>
    </message>
    <message>
        <source>Parity:</source>
        <translation>Четность:</translation>
    </message>
    <message>
        <source>Baud Rate:</source>
        <translation>Скорость (бод):</translation>
    </message>
    <message>
        <source>OK</source>
        <translation>ОК</translation>
    </message>
    <message>
        <source>Cancel</source>
        <translation>Отмена</translation>
    </message>
</context>
</TS>
