#!/bin/bash
# Copyright (c) 2026 Greg
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
build_dir="$root/build"
prefix="$HOME/.local"

# Без этих пакетов приложение не запустится, поэтому они остаются в системе.
runtime_packages=(qt6-base qt6-declarative qt6-svg qt6-wayland taglib mpv hicolor-icon-theme)
# Нужны только во время сборки; если их не было до запуска, скрипт их удалит.
build_packages=(cmake gcc make pkgconf)

if (( EUID == 0 )); then
    echo "Запустите build.sh от обычного пользователя, без sudo: права нужны только для установки пакетов." >&2
    exit 1
fi

declare -A installed_before=()
if command -v pacman >/dev/null 2>&1; then
    while IFS= read -r package; do
        installed_before["$package"]=1
    done < <(pacman -Qq)
fi

missing_runtime=()
missing_build=()
if command -v pacman >/dev/null 2>&1; then
    for package in "${runtime_packages[@]}"; do
        [[ -n ${installed_before["$package"]+x} ]] || missing_runtime+=("$package")
    done
    for package in "${build_packages[@]}"; do
        [[ -n ${installed_before["$package"]+x} ]] || missing_build+=("$package")
    done
else
    missing_tools=()
    for tool in cmake g++ make pkg-config; do
        command -v "$tool" >/dev/null 2>&1 || missing_tools+=("$tool")
    done
    if (( ${#missing_tools[@]} )); then
        echo "Pacman не найден, а для сборки не хватает: ${missing_tools[*]}." >&2
        echo "Установите Qt 6, TagLib, mpv и инструменты сборки вручную." >&2
        exit 1
    fi
    echo "Pacman не найден: собираю с уже установленными зависимостями."
fi

missing_packages=("${missing_runtime[@]}" "${missing_build[@]}")
privilege=()
if (( ${#missing_packages[@]} )); then
    if command -v sudo >/dev/null 2>&1; then
        privilege=(sudo)
    elif command -v doas >/dev/null 2>&1; then
        privilege=(doas)
    else
        echo "Для установки пакетов нужен sudo или doas." >&2
        exit 1
    fi
    echo "Устанавливаю недостающие пакеты: ${missing_packages[*]}"
    "${privilege[@]}" pacman -S --needed --noconfirm "${missing_packages[@]}"
fi

# Запоминаем всё, что появилось после установки зависимостей: из этих пакетов
# после сборки можно удалить только временные пакеты сборки и их зависимости.
declare -A installed_now=()
new_build_packages=("${missing_build[@]}")
if (( ${#new_build_packages[@]} )); then
    while IFS= read -r package; do
        [[ -n ${installed_before["$package"]+x} ]] || installed_now["$package"]=1
    done < <(pacman -Qq)
fi

cleanup_build_packages() {
    local status=$?
    trap - EXIT INT TERM
    (( ${#new_build_packages[@]} )) || exit "$status"

    set +e
    echo "Убираю временные пакеты сборки..."
    "${privilege[@]}" pacman -R --noconfirm "${new_build_packages[@]}"

    # Удаляем только новые осиротевшие зависимости, не трогая то, что было
    # установлено до запуска скрипта.
    while :; do
        orphans=()
        while IFS= read -r package; do
            [[ -n ${installed_now["$package"]+x} ]] || continue
            keep=0
            for runtime in "${runtime_packages[@]}"; do
                if [[ "$package" == "$runtime" ]]; then
                    keep=1
                    break
                fi
            done
            (( keep )) || orphans+=("$package")
        done < <(pacman -Qdtq 2>/dev/null || true)
        (( ${#orphans[@]} )) || break
        "${privilege[@]}" pacman -R --noconfirm "${orphans[@]}" || break
    done
    exit "$status"
}
trap cleanup_build_packages EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

echo "Собираю pcmx..."
cmake -S "$root" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$build_dir" -j"$(nproc)"

if [[ "${PCMX_SKIP_TESTS:-0}" != "1" ]]; then
    echo "Запускаю тесты..."
    QT_QPA_PLATFORM=offscreen ctest --test-dir "$build_dir" --output-on-failure --no-tests=error
fi

echo "Устанавливаю в $prefix..."
# Иконку может вести набор иконок рабочего стола через симлинк и перерисовывать
# её под текущую тему. Сохраняем такую ссылку, чтобы установка её не заменила.
icon_path="$prefix/share/icons/hicolor/scalable/apps/pcmx.svg"
icon_link_target=""
if [[ -L "$icon_path" ]]; then
    icon_link_target="$(readlink "$icon_path")"
fi
cmake --install "$build_dir" --prefix "$prefix"
if [[ -n "$icon_link_target" ]]; then
    ln -sfn "$icon_link_target" "$icon_path"
fi

# Наборы иконок Omarchy умеют перерисовывать иконки приложений в цветах темы,
# если для приложения есть шаблон. Устанавливаем его в активный набор и
# перерисовываем иконку, когда такой набор есть в системе.
if command -v omarchy-theme-set-icons >/dev/null 2>&1 &&
    [[ -d "$HOME/.local/state/omarchy/current/theme" ]]; then
    icon_set="$(omarchy-icons-current --id 2>/dev/null || true)"
    if [[ -z "$icon_set" && -r "$HOME/.local/state/omarchy/current/icons.name" ]]; then
        IFS= read -r icon_set <"$HOME/.local/state/omarchy/current/icons.name"
    fi
    icon_set="${icon_set:-papercraft}"
    if [[ "$icon_set" != "original" ]]; then
        icon_template_dir="$HOME/.config/omarchy/icons/$icon_set"
        mkdir -p "$icon_template_dir"
        install -m 0644 "$root/share/pcmx.svg.tpl" "$icon_template_dir/pcmx.svg.tpl"

        # Обычный файл мешает набору иконок заменить иконку своей ссылкой на
        # перерисованный вариант. Убираем его только перед успешной отрисовкой
        # и возвращаем запасную иконку, если она не получилась.
        if [[ ! -L "$icon_path" ]]; then
            rm -f "$icon_path"
        fi
        omarchy_root="$(cd "$(dirname "$(command -v omarchy-theme-set-icons)")/.." && pwd)"
        if ! OMARCHY_PATH="${OMARCHY_PATH:-$omarchy_root}" omarchy-theme-set-icons >/dev/null 2>&1; then
            echo "Не удалось перерисовать иконку в цветах темы, оставляю обычную." >&2
        fi
        if [[ ! -e "$icon_path" ]]; then
            install -Dm644 "$root/share/pcmx.svg" "$icon_path"
        fi
    fi
fi

# В пользовательской установке прописываем абсолютный путь: лаунчер может не
# знать про ~/.local/bin в PATH.
desktop_file="$prefix/share/applications/pcmx.desktop"
if [[ -f "$desktop_file" ]]; then
    exec_path="$prefix/bin/pcmx"
    sed -i "s|^Exec=.*|Exec=\"${exec_path}\"|" "$desktop_file"
fi

applications_dir="$prefix/share/applications"
icons_dir="$prefix/share/icons/hicolor"
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$applications_dir" >/dev/null 2>&1 || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1 && [[ -f "$icons_dir/index.theme" ]]; then
    gtk-update-icon-cache -q -t -f "$icons_dir" >/dev/null 2>&1 || true
fi
if command -v xdg-desktop-menu >/dev/null 2>&1; then
    xdg-desktop-menu forceupdate --mode user >/dev/null 2>&1 || true
fi
if command -v kbuildsycoca6 >/dev/null 2>&1; then
    kbuildsycoca6 --noincremental >/dev/null 2>&1 || true
elif command -v kbuildsycoca5 >/dev/null 2>&1; then
    kbuildsycoca5 --noincremental >/dev/null 2>&1 || true
fi

echo "Готово: $prefix/bin/pcmx. Приложение появилось в списке приложений и доке."
