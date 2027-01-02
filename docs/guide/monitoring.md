# Monitoring without Prometheus

You can watch the stick with Uptime Kuma, Home Assistant or Telegraf. All
three read what the stick already serves; nothing is installed on the stick
and it sends nothing anywhere.

Your monitoring computer must first reach the stick:
[Reach the stick from your network](router.md).

## What you can read

- **The metrics**, at `http://192.168.1.1:9100/metrics`. Plain text, one
  value per line, no login. This is what Prometheus reads too. A few of them:

  | metric | meaning |
  |---|---|
  | `gpon_onu_state` | the state of the line; 5 is O5, working |
  | `gpon_rx_power_dbm` | light received, in dBm. The line is absent when there is no reading |
  | `gpon_tx_power_dbm` | light sent, in dBm |
  | `gpon_temperature_celsius` | temperature of the optical module |

  The full list is in the
  [metrics reference](https://github.com/AndreZiviani/odi-sfp-exporter/blob/main/docs/METRICS.md).

- **The line status of the web UI**, at
  `http://192.168.1.1/api/pon-state`, no login, **off by default**. Turn it
  on under System > Access, "Fibre status on the sign-in page". It answers
  `{"state":"registered"}`, `{"state":"not_registered"}` or
  `{"state":"unknown"}`, and an empty answer while it is off. Anyone who can
  open the sign-in page can then read it.

Ask once a minute or so. The stick answers one metrics request at a time, and
each request makes it read the hardware.

Replace `192.168.1.1` with your stick's address in every example.

## Uptime Kuma

*Checked with Uptime Kuma 2 in a container, against a copy of the stick's
metrics, not against a stick.*

Add New Monitor:

| field | value |
|---|---|
| Monitor Type | HTTP(s) - Keyword |
| URL | `http://192.168.1.1:9100/metrics` |
| Keyword | `gpon_onu_state 5` |
| Heartbeat Interval | 60 |

The monitor is up while the line is in O5. It is down in any other state,
and also when the stick does not answer.

With the line status switched on, you can use the URL
`http://192.168.1.1/api/pon-state` with the keyword `"registered"`, quotes
included.

## Home Assistant

*Checked with Home Assistant in a container, against a copy of the stick's
metrics, not against a stick.*

In `configuration.yaml`, with a
[RESTful integration](https://www.home-assistant.io/integrations/rest/):

```yaml
rest:
  - resource: http://192.168.1.1:9100/metrics
    scan_interval: 60
    timeout: 10
    sensor:
      - name: "Fibre ONU state"
        unique_id: odi_stick_onu_state
        value_template: >-
          {{ value | regex_findall('(?m)^gpon_onu_state ([0-9]+)') | first | default(none) }}
      - name: "Fibre receive power"
        unique_id: odi_stick_rx_power
        unit_of_measurement: "dBm"
        device_class: signal_strength
        state_class: measurement
        value_template: >-
          {{ value | regex_findall('(?m)^gpon_rx_power_dbm (-?[0-9.]+)') | first | default(none) }}
      - name: "Fibre module temperature"
        unique_id: odi_stick_temperature
        unit_of_measurement: "°C"
        device_class: temperature
        state_class: measurement
        value_template: >-
          {{ value | regex_findall('(?m)^gpon_temperature_celsius (-?[0-9.]+)') | first | default(none) }}
```

Restart Home Assistant. A value the stick does not report shows as
"unknown"; a stick that does not answer shows as "unavailable". A `rest:`
block that you already have takes the `- resource:` item as one more entry.

## Telegraf

*Checked with Telegraf in a container, against a copy of the stick's
metrics, not against a stick.*

```toml
[[inputs.prometheus]]
  urls = ["http://192.168.1.1:9100/metrics"]
  metric_version = 2
  interval = "60s"
  ## Leave this line out to collect everything the stick reports.
  fieldinclude = ["gpon_onu_state", "gpon_rx_power_dbm", "gpon_tx_power_dbm", "gpon_temperature_celsius"]
```

Try it with `telegraf --config telegraf.conf --test`: it prints the values
once and sends them nowhere. The options are in the
[plugin's page](https://github.com/influxdata/telegraf/blob/master/plugins/inputs/prometheus/README.md).
Older Telegraf versions call `fieldinclude` by another name, `fieldpass`.

## Anything else

A script can do the same with `curl`:

```sh
curl -s -m 10 http://192.168.1.1:9100/metrics | awk '$1 == "gpon_onu_state" { print $2 }'
```
