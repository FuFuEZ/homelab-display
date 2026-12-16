#pragma once
// Reine Parser für Proxmox-API-Antworten (ohne Netzwerk, damit sie separat testbar sind).
#include "app_state.h"
#include <vector>

struct BridgeHost {
  uint8_t idx = 0;
  String name, url, error;
  String mac;          // aus der ARP-Tabelle der Bridge (für Wake-on-LAN)
  bool ok = false;
};

namespace pveparse {
  // GET <bridge>/api/v1/proxmox -> Hosts, Nodes, Gäste (bereits mit IPs)
  bool bridgeState(const char *json, std::vector<BridgeHost> &hosts, std::vector<NodeInfo> &nodes,
                   std::vector<GuestInfo> &guests, String &err);
  // GET /api2/json/cluster/resources  -> Nodes + Gäste (qemu/lxc)
  bool resources(const char *json, uint8_t hostIdx, std::vector<NodeInfo> &nodes,
                 std::vector<GuestInfo> &guests, String &err);
  // GET /api2/json/version -> "9.2.4"
  String version(const char *json);
  // GET /nodes/{node}/lxc/{vmid}/interfaces -> erste passende IPv4
  String lxcIp(const char *json, const String &preferPrefix);
  // GET /nodes/{node}/qemu/{vmid}/agent/network-get-interfaces -> erste passende IPv4
  String agentIp(const char *json, const String &preferPrefix);
  // "https://192.168.178.69:8006" -> "192.168.178."
  String subnetPrefix(const String &url);
}
