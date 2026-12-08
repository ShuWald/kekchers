cat > ~/check_all.sh <<'EOF'
#!/bin/bash

USER_NAME=$(whoami)

printf "%-15s %8s %8s %10s %10s\n" \
    "HOST" "LOAD" "CORES" "RAM_FREE" "USERS"

for i in $(seq 1 48); do
    host="circinus-$i"

    result=$(ssh -o ConnectTimeout=2 \
        -o BatchMode=yes \
        "$USER_NAME@$host" '
        awk "{print $1}" /proc/loadavg
        nproc
        awk "/MemAvailable/ {printf \"%.1fG\", \$2/1048576}" /proc/meminfo
        who | wc -l
    ' 2>/dev/null | paste -sd " ")

    if [ -n "$result" ]; then
        read load cores ram users <<< "$result"
        printf "%-15s %8s %8s %10s %10s\n" \
            "$host" "$load" "$cores" "$ram" "$users"
    else
        printf "%-15s %s\n" "$host" "UNAVAILABLE"
    fi
done
EOF

chmod +x ~/check_all.sh
~/check_all.sh