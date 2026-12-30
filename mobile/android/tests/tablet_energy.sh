#!/system/bin/sh
# Read-only telemetry for a single foreground tablet QA run.
set -u

[ "$#" -eq 1 ] && [ -d "$1" ] || exit 2
dir=$1
umask 077

trim() {
    trimmed=${1#"${1%%[![:space:]]*}"}
    trimmed=${trimmed%"${trimmed##*[![:space:]]}"}
}

read_integer() {
    number=$1
    case ${number#-} in
        ''|*[!0-9]*) number=NA ;;
    esac
}

boolean() {
    case $1 in
        true) number=1 ;;
        false) number=0 ;;
        *) number=NA ;;
    esac
}

# Convert a signed integer of tenths to decimal Celsius without floating point.
tenths() {
    read_integer "$1"
    [ "$number" != NA ] || return 0
    digits=${number#-}
    sign=${number%"$digits"}
    whole=${digits%?}
    fraction=${digits#"$whole"}
    number=${sign}${whole:-0}.${fraction}
}

# Compare temperatures to millidegree precision, retaining the original value.
thermal_number() {
    number=$1
    digits=${number#-}
    case $digits in
        *.*) whole=${digits%%.*}; fraction=${digits#*.} ;;
        *) whole=$digits; fraction=0 ;;
    esac
    case $whole in ''|*[!0-9]*) return 1 ;; esac
    case $fraction in ''|*[!0-9]*) return 1 ;; esac
    # Shell arithmetic treats leading zeroes as octal, so remove them.
    whole=${whole#"${whole%%[!0]*}"}
    fraction=${fraction}000
    fraction=${fraction%"${fraction#???}"}
    fraction=${fraction#"${fraction%%[!0]*}"}
    # Guard against unrepresentable values and non-temperature sentinel values.
    [ "${#whole}" -le 5 ] || return 1
    scaled=$(( ${whole:-0} * 1000 + ${fraction:-0} ))
    case $number in -*) scaled=$(( -scaled )) ;; esac
}

printf '%s\n' 'epoch_ms	battery_service_c	voltage_mv	level_pct	charge_uah	battery_current_raw	usb_powered	ac_powered	wireless_powered	battery_status	thermal_status	thermal_battery_c	cpu_max_c	gpu_max_c	skin_max_c' > "$dir/energy.tsv" || exit 1

start=$(date +%s) || exit 1
while [ ! -e "$dir/stop" ]; do
    now=$(date +%s) || exit 1
    [ "$((now - start))" -lt 900 ] || break
    read_integer "$(date +%s%3N)"
    epoch_ms=$number
    battery_c=NA voltage=NA level=NA charge=NA current=NA usb=NA ac=NA wireless=NA status=NA
    while IFS= read -r line; do
        case $line in *:*) ;; *) continue ;; esac
        trim "${line%%:*}"
        key=$trimmed
        trim "${line#*:}"
        case $key in
            temperature) tenths "$trimmed"; battery_c=$number ;;
            voltage) read_integer "$trimmed"; voltage=$number ;;
            level) read_integer "$trimmed"; level=$number ;;
            'Charge counter') read_integer "$trimmed"; charge=$number ;;
            'Battery current') read_integer "$trimmed"; current=$number ;;
            'USB powered') boolean "$trimmed"; usb=$number ;;
            'AC powered') boolean "$trimmed"; ac=$number ;;
            'Wireless powered') boolean "$trimmed"; wireless=$number ;;
            status) read_integer "$trimmed"; status=$number ;;
        esac
    done <<EOF
$(dumpsys battery 2>/dev/null)
EOF

    thermal_status=NA thermal_battery=NA cpu=NA gpu=NA skin=NA
    battery_max=0 cpu_max=0 gpu_max=0 skin_max=0
    while IFS= read -r line; do
        trim "$line"
        case $trimmed in
            'Thermal Status:'*)
                trim "${trimmed#*:}"
                read_integer "$trimmed"
                thermal_status=$number
                continue ;;
        esac
        case $line in
            *'Temperature{'*'mValue='*'mType='*) ;;
            *) continue ;;
        esac
        value=${line#*mValue=}
        value=${value%%,*}
        trim "$value"
        thermal_number "$trimmed" || continue
        type=${line#*mType=}
        type=${type%%,*}
        trim "$type"
        case $trimmed in
            0) if [ "$cpu" = NA ] || [ "$scaled" -gt "$cpu_max" ]; then cpu=$number cpu_max=$scaled; fi ;;
            1) if [ "$gpu" = NA ] || [ "$scaled" -gt "$gpu_max" ]; then gpu=$number gpu_max=$scaled; fi ;;
            2) if [ "$thermal_battery" = NA ] || [ "$scaled" -gt "$battery_max" ]; then thermal_battery=$number battery_max=$scaled; fi ;;
            3) if [ "$skin" = NA ] || [ "$scaled" -gt "$skin_max" ]; then skin=$number skin_max=$scaled; fi ;;
        esac
    done <<EOF
$(dumpsys thermalservice 2>/dev/null)
EOF
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
        "$epoch_ms" "$battery_c" "$voltage" "$level" "$charge" "$current" \
        "$usb" "$ac" "$wireless" "$status" "$thermal_status" "$thermal_battery" \
        "$cpu" "$gpu" "$skin" >> "$dir/energy.tsv" || exit 1
    sleep 1.5
done
