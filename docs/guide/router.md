# Reach the stick from your network

The stick sits in the SFP port of your router or host, and its address
(usually `192.168.1.1`) is not part of your home network. This page gives the
steps to open its web UI from a computer at home, on six kinds of router and
host. It also covers scraping the metrics, receiving the log and running two
sticks.

> [!IMPORTANT]
> **How far each recipe was checked.** Only the Linux commands were run, on
> simulated networks inside one computer, without a stick and without a
> Proxmox host. The OPNsense, pfSense, MikroTik, OpenWrt and UniFi steps
> were **not run on those products**. Their menu names and commands come from
> the documentation or source code named in each section, and your version may
> differ. If a step is
> wrong on your router, please
> [open an issue](https://github.com/AndreZiviani/odi-oss/issues).

> [!CAUTION]
> **Keep the stick on your home side.** Do not forward any port from the
> internet to it. If you need it from outside your home, use a VPN into your
> home network first.

## The idea

Your router needs two things:

1. **An address in the stick's network** on the port that holds the stick,
   for example `192.168.1.2/24`. It goes beside the PPPoE or DHCP connection
   that already uses that port. Give it no gateway.
2. **A way back for the answers.** The stick has no default route, so it can
   only answer addresses in its own network. The usual fix is a **NAT rule**:
   the router rewrites your computer's address to its own `192.168.1.2`. The
   other fix is a route on the stick, [described below](#a-route-on-the-stick-in-place-of-nat).

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart LR
    pc["Computer<br>192.168.10.20"] --- rt["Router<br>192.168.1.2 on the stick port,<br>NAT toward the stick"] --- st["Stick<br>192.168.1.1"]
```

The examples use these values. Put your own in their place:

| what | example |
|---|---|
| Stick | `192.168.1.1/24` |
| Router, on the stick's port | `192.168.1.2/24` |
| Home network | `192.168.10.0/24` |

**Do this when a short outage is acceptable.** Applying a network change on a
router can drop the internet connection or your session for a moment. Change
only what the recipe lists, and leave your PPPoE or DHCP connection as it is.

**Before you start:** your home network must not use the same addresses as
the stick. Many routers, OpenWrt, OPNsense and pfSense among them, come with
`192.168.1.1` as their own home address, the same as the stick. If your home
network is `192.168.1.x`, change one of the two first:
["When your home network uses the same addresses"](getting-started.md#when-your-home-network-uses-the-same-addresses).

**The address goes on the port itself**, not on the PPPoE connection and not
on the ISP's VLAN: the stick's address is untagged. The exception is a
[management VLAN](vlans.md#reaching-the-stick-on-a-vlan-of-its-own) that you
turned on.

## OPNsense

*Not run on OPNsense.* Menu names from the documentation:
[interfaces](https://docs.opnsense.org/manual/interfaces.html),
[virtual IPs](https://docs.opnsense.org/manual/firewall_vip.html),
[source NAT](https://docs.opnsense.org/manual/nat.html). The same setup is
described in a
[forum how-to](https://forum.opnsense.org/index.php?topic=50678.0).

1. Add the address.
   - **WAN is PPPoE or on a VLAN:** the port itself is free. Open Interfaces >
     Assignments and add the port that holds the stick. Edit the new
     interface: enable it, set "IPv4 Configuration Type" to "Static IPv4",
     enter `192.168.1.2/24`, leave the gateway rules empty, save and apply.
   - **WAN is DHCP straight on the port:** open Interfaces > Virtual IPs >
     Settings and add one with Mode "IP Alias", Interface "WAN", address
     `192.168.1.2/24`.
2. Open Firewall > NAT > Source NAT (Outbound). Choose the hybrid mode and
   save. Add a rule: Interface is the one from step 1, source is your home
   network, destination is `192.168.1.0/24`. For the translation choose the
   interface address in the first case, and `192.168.1.2` in the second
   (there the interface address is your public one). Save and apply.
3. The LAN rules that OPNsense installs allow this traffic. If you removed
   them, allow your home network to `192.168.1.1`.

## pfSense

*Not run on pfSense.* From Netgate's recipe
[Accessing a CPE/Modem from Inside the Firewall](https://docs.netgate.com/pfsense/en/latest/recipes/modem-access.html).

1. Add the address.
   - **WAN is PPPoE or on a VLAN:** open Interfaces > Assignments. In
     "Available network ports" pick the **physical** port of the stick (not
     the PPPoE device) and click Add. Open the new interface: enable it,
     name it for example `STICK`, set "IPv4 Configuration Type" to Static,
     address `192.168.1.2/24`, "IPv4 Upstream Gateway" to None. Save, then
     Apply Changes.
   - **WAN is DHCP straight on the port:** open Firewall > Virtual IPs and
     add an [IP Alias](https://docs.netgate.com/pfsense/en/latest/firewall/virtual-ip-addresses.html)
     `192.168.1.2/24` on WAN. This case is not in the recipe.
2. Open Firewall > NAT > Outbound. Select "Hybrid Outbound NAT" and save.
   Add a rule: Interface `STICK` (or WAN), Source your home network,
   Destination `192.168.1.0/24`, Translation "Interface Address" (with the
   virtual IP, pick `192.168.1.2`). Save, then Apply Changes.

## MikroTik (RouterOS)

*Not run on RouterOS.* Command forms from the documentation:
[addresses](https://manual.mikrotik.com/docs/getting-started/networking-fundamentals/),
[NAT](https://manual.mikrotik.com/docs/firewall-and-quality-of-service/firewall/nat/).
The examples use `sfp-sfpplus1`: use the name of your SFP port, often `sfp1`.

```
/ip/address/add address=192.168.1.2/24 interface=sfp-sfpplus1
/ip/firewall/nat/add chain=srcnat action=masquerade out-interface=sfp-sfpplus1 dst-address=192.168.1.0/24
```

- If the port belongs to a bridge, put the address on the bridge and use its
  name in both commands.
- The PPPoE client stays as it is.
- The [default RouterOS firewall](https://manual.mikrotik.com/docs/firewall-and-quality-of-service/firewall/)
  may drop what the stick itself sends to the
  router (NTP, log). If you use those, add an input rule that accepts them
  from `192.168.1.1`, above the drop rules.

## OpenWrt

*Not run on OpenWrt.* The menu names and the default `wan` zone were checked in
the OpenWrt and LuCI source code, for release 21.02 or later. The wiki page
[Accessing the modem through the router](https://openwrt.org/docs/guide-user/network/wan/access.modem.through.nat)
covers the same task; we could not open it while writing this.

In LuCI (the web page):

1. Network > Interfaces > "Add new interface...". Name `stick`, protocol
   "Static address", device the **physical** WAN port (for example `eth1`,
   not `pppoe-wan` and not `eth1.100`).
2. Give it the address `192.168.1.2` and netmask `255.255.255.0`. No gateway.
3. On the tab "Firewall Settings", under "Create / Assign firewall-zone",
   pick the `wan` zone. That zone already does NAT.
4. Save, then Save & Apply.

The same from the command line. Check first that zone 1 is `wan`
(`uci get firewall.@zone[1].name`), and set your own port name:

```sh
uci set network.stick=interface
uci set network.stick.proto='static'
uci set network.stick.device='eth1'
uci set network.stick.ipaddr='192.168.1.2'
uci set network.stick.netmask='255.255.255.0'
uci add_list firewall.@zone[1].network='stick'
uci commit
service network reload
service firewall restart
```

`reload` applies what changed. Do not use `service network restart` here: it
takes every interface down first, the internet connection and your own session
included.

The `wan` zone usually refuses connections **to the router**. If the stick
should use the router for NTP, allow that in a traffic rule.

## UniFi

*Not run on a UniFi gateway.* UniFi is the recipe we know least about, and we
found no official page for it. The steps are those of the community page
[Accessing the ONT](https://pon.wiki/guides/accessing-the-ont/), which does
this over SSH, because UniFi ties its own settings to the PPPoE or VLAN
interface and not to the physical port.

1. Enable SSH on the gateway and log in.
2. Find the name of the WAN port with `ip addr` (the physical port of the
   stick, not `ppp0`).
3. Add the address and the NAT rule, with your port in place of `eth9`:

   ```sh
   ip addr add 192.168.1.2/24 dev eth9
   iptables -t nat -A POSTROUTING -o eth9 -d 192.168.1.1 -j SNAT --to 192.168.1.2
   ```

Both are **temporary**. That page says they are lost at the next power cycle
or settings change in the web page, and must be entered again. Running them at
each boot takes a community boot script, which a UniFi update may break.

## Linux or Proxmox host

For a computer that holds the stick in its own network card, as a router or
as the Proxmox host. In the examples the card is `enp1s0`: find yours with
`ip link`. If a virtual machine is the router and the card is passed through
to it, do these steps inside that machine instead. If the card is part of a
bridge, use the bridge name.

To try it now (gone after a reboot):

```sh
ip addr add 192.168.1.2/24 dev enp1s0
ip link set enp1s0 up
```

The host itself can now reach the stick. For **other computers** that go
through this host, also forward and NAT:

```sh
sysctl -w net.ipv4.ip_forward=1
iptables -t nat -A POSTROUTING -o enp1s0 -d 192.168.1.0/24 -j MASQUERADE
```

If the host's firewall drops forwarded traffic, allow it toward `enp1s0`.
Those other computers must use this host to reach `192.168.1.x`: it is
automatic when the host is their router, and needs a static route otherwise.

To keep it, on Proxmox or Debian (with no line for the card yet) put this in `/etc/network/interfaces` and
apply it with `ifreload -a`
([Proxmox network configuration](https://pve.proxmox.com/pve-docs/chapter-sysadmin.html#sysadmin_network_configuration)):

```
auto enp1s0
iface enp1s0 inet static
    address 192.168.1.2/24
    post-up   sysctl -w net.ipv4.ip_forward=1
    post-up   iptables -t nat -A POSTROUTING -o enp1s0 -d 192.168.1.0/24 -j MASQUERADE
    post-down iptables -t nat -D POSTROUTING -o enp1s0 -d 192.168.1.0/24 -j MASQUERADE
```

If the file already has an `iface enp1s0` line, do not write a second one and
do not change its `dhcp`, `manual` or `static` word: that could take your
connection down. Keep it, and add these lines under it:

```
    post-up   ip addr add 192.168.1.2/24 dev enp1s0
    post-up   sysctl -w net.ipv4.ip_forward=1
    post-up   iptables -t nat -A POSTROUTING -o enp1s0 -d 192.168.1.0/24 -j MASQUERADE
    post-down iptables -t nat -D POSTROUTING -o enp1s0 -d 192.168.1.0/24 -j MASQUERADE
```

`ifreload -a` applies the whole file, so read it over first, above all on a
host that you reach only over the network.

## Check that it works

1. From the router or the host: `ping 192.168.1.1`. No answer means the
   address is on the wrong port or interface, or the stick has another
   address.
2. From a computer at home: open `http://192.168.1.1/`. If step 1 works and
   this does not, the NAT rule (or the route) is missing or does not match.
3. The metrics need no login, so they make a quick test:
   `curl http://192.168.1.1:9100/metrics`.

Still nothing: ["Cannot reach the web UI"](troubleshooting.md#cannot-reach-the-web-ui).

## Scrape the metrics

The stick serves its metrics on port 9100, without a login. With the NAT rule
in place, Prometheus on your home network scrapes `192.168.1.1:9100` like any
other target:

```yaml
scrape_configs:
  - job_name: gpon
    static_configs:
      - targets: ['192.168.1.1:9100']
```

Without Prometheus, see [Monitoring without Prometheus](monitoring.md).

## Receive the stick's log

Here the stick starts the connection, so NAT does not help.

- **The receiver is on the router or host** that holds the stick: set
  "Remote syslog server" (`SYSLOG_SERVER`) under Config > Services to
  `192.168.1.2`. Something there must listen on UDP port 514, and its
  firewall must let the stick in.
- **The receiver is another computer at home:** the stick needs a
  [route](#a-route-on-the-stick-in-place-of-nat) to it. Set the static route,
  then `SYSLOG_SERVER` to that computer's address. The router's firewall must
  allow `192.168.1.1` to reach it on UDP 514.

On OPNsense or pfSense with the virtual IP on a DHCP WAN, "Block private
networks" on WAN also drops what the stick starts. A receiver behind that
firewall then needs an exception; the
[forum how-to](https://forum.opnsense.org/index.php?topic=50678.0) shows
ways to do it.

The same holds for `NTP_SERVER`, where the router is often the easy choice if
it offers NTP. The settings are described in
[Time, logs and multicast](settings.md#time-logs-and-multicast).

## A route on the stick, in place of NAT

Under Config > Network, "Static routes" (`LAN_ROUTES`), enter:

```
192.168.10.0/24 via 192.168.1.2
```

It reads: to reach the home network, send to the router. Save. It is a trial:
open the page and press **Keep** within 90 seconds, or the stick goes back.
The router must forward between the two networks, without NAT toward the
stick. The full rules are in [SETTINGS.md](../SETTINGS.md#management-address-trial)
and the `LAN_ROUTES` row there.

## Two sticks on one router

Two sticks come with the same address, `192.168.1.1`, and a router cannot
have the same network on two ports. Change one of them first, for example to
`192.168.2.1`: connect that stick directly to a computer and follow
["When your home network uses the same addresses"](getting-started.md#when-your-home-network-uses-the-same-addresses).
Then follow a recipe above once for each port, with `192.168.2.2/24` and
`192.168.2.0/24` for the second one.
