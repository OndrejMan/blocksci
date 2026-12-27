#!/usr/bin/env bash
# Bitcoin Core 29.1 and jq. Run with an empty destination directory.
# Only the blocks and the public addresses/txids are part of the fixture.
set -euo pipefail
out=${1:?Specify the test/files/taproot/btc directory}
mkdir -p "$out/regtest/blocks"
datadir=$(mktemp -d)
rpc() { bitcoin-cli -regtest -datadir="$datadir" -rpcwait "$@"; }
bitcoind -regtest -datadir="$datadir" -daemonwait -listen=0 -connect=0 -dnsseed=0 \
    -blocksxor=0 -fallbackfee=0.0002 -acceptnonstdtxn=1 -par=1
trap 'rpc stop >/dev/null' EXIT
rpc createwallet fixture >/dev/null
miner=$(rpc getnewaddress "" bech32)
rpc generatetoaddress 101 "$miner" >/dev/null

# Three sets of five equal P2TR inputs. Reuse one program in the next block.
for i in {0..14}; do
    sources[i]=$(rpc getnewaddress "" bech32m)
done
payments=$(printf '%s\n' "${sources[@]}" | jq -Rn '[inputs | {(.) : 0.00101}] | add')
fund=$(rpc sendmany "" "$payments")
rpc generatetoaddress 1 "$miner" >/dev/null
coins=$(rpc getrawtransaction "$fund" true "$(rpc getbestblockhash)" |
    jq '[.vout[] | select(.value == 0.00101) | .n]')

# Vary only the first output. Test the same 32 bytes under v2, and a
# two-byte v1 anchor, which must both stay outside the P2TR category.
script=$(rpc getaddressinfo "${sources[0]}" | jq -r .scriptPubKey)
for i in 0 1 2; do
    inputs=$(jq --arg txid "$fund" --argjson n "$i" \
        '.[5*$n:5*$n+5] | map({txid: $txid, vout: .})' <<<"$coins")
    outputs=$(printf '%s\n' "${sources[@]:0:5}" | jq -Rn '[inputs | {(.) : 0.001}]')
    raw=$(rpc createrawtransaction "$inputs" "$outputs")
    case $i in
        1) raw=${raw/22$script/225220${script:4}} ;;
        2) raw=${raw/22$script/0451024e73} ;;
    esac
    signed=$(rpc signrawtransactionwithwallet "$raw" | jq -er 'select(.complete) | .hex')
    spends[i]=$(rpc sendrawtransaction "$signed")
done
rpc generatetoaddress 1 "$miner" >/dev/null
jq -n --arg fund "$fund" --arg address "${sources[0]}" --arg taproot "${spends[0]}" \
    --arg v2 "${spends[1]}" --arg anchor "${spends[2]}" \
    '{fund: $fund, address: $address, taproot: $taproot, v2: $v2, anchor: $anchor}' >"$out/output.json"

# Omit the preallocated zero tail of blk00000.dat.
file="$datadir/regtest/blocks/blk00000.dat"
end=0
for ((i=0; i<=103; i++)); do
    size=$(od -An -tu4 -j $((end + 4)) -N4 "$file")
    end=$((end + 8 + size))
done
head -c "$end" "$file" >"$out/regtest/blocks/blk00000.dat"
