#ifndef UAV_PERFORMANCE_METRICS_H
#define UAV_PERFORMANCE_METRICS_H

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/dsr-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/wifi-module.h"

#include <cstdint>
#include <ostream>
#include <string>
#include <iomanip>
#include <unordered_map>

// MAC-delay tracking metadata only. Packet tags do not add on-air payload bytes.
class UavMacDelayTrackingTag : public ns3::Tag
{
public:
    static ns3::TypeId GetTypeId()
    {
        static ns3::TypeId tid = ns3::TypeId("ns3::UavMacDelayTrackingTag")
                                    .SetParent<ns3::Tag>()
                                    .AddConstructor<UavMacDelayTrackingTag>();
        return tid;
    }
    ns3::TypeId GetInstanceTypeId() const override { return GetTypeId(); }
    uint32_t GetSerializedSize() const override { return 8; }
    void Serialize(ns3::TagBuffer buffer) const override { buffer.WriteU64(m_id); }
    void Deserialize(ns3::TagBuffer buffer) override { m_id = buffer.ReadU64(); }
    void Print(std::ostream& output) const override { output << "data-id=" << m_id; }
    void SetId(uint64_t id) { m_id = id; }
    uint64_t GetId() const { return m_id; }

private:
    uint64_t m_id = 0;
};

class PerformanceMetrics
{
public:
    explicit PerformanceMetrics(const std::string& protocol = "AODV")
        : m_protocol(protocol)
    {
    }

    void Connect(ns3::Ptr<ns3::Application> sender,
                 ns3::Ptr<ns3::Application> receiver,
                 uint32_t packetSize = 1024)
    {
        m_source = ns3::DynamicCast<ns3::UdpClient>(sender);
        NS_ABORT_MSG_IF(!m_source,
                        "These metrics require the fixed-interval UdpClient sender.");
        NS_ABORT_MSG_IF(packetSize == 0, "Packet size must be positive.");
        m_packetSize = packetSize;

        bool txConnected = sender->TraceConnectWithoutContext(
            "TxWithAddresses",
            ns3::MakeCallback(&PerformanceMetrics::RecordSent, this));
        bool rxConnected = receiver->TraceConnectWithoutContext(
            "RxWithAddresses",
            ns3::MakeCallback(&PerformanceMetrics::RecordReceived, this));

        NS_ABORT_MSG_IF(!txConnected || !rxConnected,
                        "Could not connect application metric traces.");
    }

    // MAC-to-MAC endpoint definition:
    // first source WifiMac::MacTx (immediately before Enqueue), to the first
    // destination WifiMac::MacRx (before upward delivery to IPv4).
    // This is a network-wide interval, not a per-link PHY airtime metric.
    void ConnectMacDelay(ns3::Ptr<ns3::NetDevice> sourceDevice,
                         ns3::Ptr<ns3::NetDevice> destinationDevice)
    {
        NS_ABORT_MSG_IF(m_macDelayEnabled, "MAC delay traces already connected.");
        NS_ABORT_MSG_IF(!m_source, "Call Connect() before ConnectMacDelay().");
        auto source = ns3::DynamicCast<ns3::WifiNetDevice>(sourceDevice);
        auto destination = ns3::DynamicCast<ns3::WifiNetDevice>(destinationDevice);
        NS_ABORT_MSG_IF(!source || !destination || source == destination,
                        "MAC delay requires different source and destination Wi-Fi devices.");
        NS_ABORT_MSG_IF(!source->GetMac() || !destination->GetMac(),
                        "Wi-Fi MAC is not installed.");
        bool txConnected = source->GetMac()->TraceConnectWithoutContext(
            "MacTx", ns3::MakeCallback(&PerformanceMetrics::RecordSourceMacTx, this));
        bool rxConnected = destination->GetMac()->TraceConnectWithoutContext(
            "MacRx", ns3::MakeCallback(&PerformanceMetrics::RecordDestinationMacRx, this));
        NS_ABORT_MSG_IF(!txConnected || !rxConnected, "Could not connect MAC delay traces.");
        m_macDelayEnabled = true;
    }

    void ConnectAodvOverhead(const ns3::NodeContainer& nodes)
    {
        for (uint32_t i = 0; i < nodes.GetN(); ++i)
        {
            auto ipv4 = nodes.Get(i)->GetObject<ns3::Ipv4L3Protocol>();
            NS_ABORT_MSG_IF(!ipv4, "Node has no IPv4 stack.");
            bool connected = ipv4->TraceConnectWithoutContext(
                "Tx",
                ns3::MakeCallback(&PerformanceMetrics::RecordIpv4Transmission, this));
            NS_ABORT_MSG_IF(!connected,
                            "Could not connect AODV transmission trace.");
        }
    }

    void ConnectDsrOverhead(const ns3::NodeContainer& nodes)
    {
        for (uint32_t i = 0; i < nodes.GetN(); ++i)
        {
            auto ipv4 = nodes.Get(i)->GetObject<ns3::Ipv4L3Protocol>();
            NS_ABORT_MSG_IF(!ipv4, "Node has no IPv4 stack.");
            bool connected = ipv4->TraceConnectWithoutContext(
                "Tx",
                ns3::MakeCallback(&PerformanceMetrics::RecordDsrTransmission, this));
            NS_ABORT_MSG_IF(!connected,
                            "Could not connect DSR transmission trace.");
        }
    }

    void ConnectOlsrOverhead(const ns3::NodeContainer& nodes)
    {
        for (uint32_t i = 0; i < nodes.GetN(); ++i)
        {
            auto ipv4 = nodes.Get(i)->GetObject<ns3::Ipv4L3Protocol>();
            NS_ABORT_MSG_IF(!ipv4, "Node has no IPv4 stack.");
            bool connected = ipv4->TraceConnectWithoutContext(
                "Tx",
                ns3::MakeCallback(&PerformanceMetrics::RecordOlsrTransmission, this));
            NS_ABORT_MSG_IF(!connected,
                            "Could not connect OLSR transmission trace.");
        }
    }

    void Report(std::ostream& output) const
    {
        ValidateMacTracking();
        output << "Packets generated (PDR denominator): " << m_sentPackets << '\n'
               << "Packets accepted by source socket: " << SocketAcceptedPackets() << '\n'
               << "Packets received: " << m_receivedPackets << '\n';

        if (m_sentPackets > 0)
        {
            output << "Packet delivery ratio: "
                   << 100.0 * static_cast<double>(m_receivedPackets) /
                          static_cast<double>(m_sentPackets)
                   << "%\n";
        }
        else
        {
            output << "Packet delivery ratio: N/A (no packets generated)\n";
        }

        if (m_receivedPackets > 0)
        {
            output << "Average application end-to-end delay: "
                   << m_delaySumSeconds / static_cast<double>(m_receivedPackets)
                   << " seconds\n";
        }
        else
        {
            output << "Average application end-to-end delay: N/A (no packets received)\n";
        }

        if (m_macDelayEnabled)
        {
            output << "MAC timing endpoints: first source MacTx -> first destination MacRx\n"
                   << "Unique data packets reaching source MAC: " << m_macTimings.size() << '\n'
                   << "Unique data packets received at destination MAC: " << m_macReceivedPackets << '\n'
                   << "Repeated source MAC entries ignored: " << m_macRepeatedTx << '\n'
                   << "Duplicate destination MAC arrivals ignored: " << m_macDuplicateRx << '\n';
            if (m_macReceivedPackets > 0)
            {
                output << "Average MAC-to-MAC delay (primary delay metric): "
                       << m_macDelaySumSeconds / static_cast<double>(m_macReceivedPackets)
                       << " seconds\n";
            }
            else
            {
                output << "Average MAC-to-MAC delay: N/A (no tracked MAC deliveries)\n";
            }
            output << "MAC tracking errors: 0\n";
        }

        output << m_protocol << " control-packet transmissions: "
               << m_controlPackets << '\n'
               << m_protocol << " control traffic, including IP headers: "
               << m_controlBytes << " bytes\n";
    }

    void WriteCsv(std::ostream& output,
                  uint32_t nUavs,
                  double simulationTime,
                  uint32_t runNumber) const
    {
        ValidateMacTracking();
        output << std::setprecision(12);
        output << "protocol,uavs,duration_s,seed,run,"
                  "packets_sent,packets_received,pdr_pct,"
                  "mean_delay_s,control_tx_packets,control_ip_bytes,"
                  "packets_socket_accepted,measurement_version,delay_measurement,"
                  "application_mean_delay_s,mac_to_mac_mean_delay_s,"
                  "mac_tx_unique_packets,mac_rx_unique_packets,mac_repeated_tx_events,"
                  "mac_duplicate_rx_events,mac_tracking_errors\n";

        output << m_protocol << ','
               << nUavs << ','
               << simulationTime << ','
               << ns3::RngSeedManager::GetSeed() << ','
               << runNumber << ','
               << m_sentPackets << ','
               << m_receivedPackets << ',';

        if (m_sentPackets > 0)
        {
            output << 100.0 * static_cast<double>(m_receivedPackets) /
                          static_cast<double>(m_sentPackets);
        }
        output << ',';
        // With MAC tracing connected, mean_delay_s is MAC-to-MAC delay.
        // The old application metric is preserved in application_mean_delay_s.
        if (m_macDelayEnabled && m_macReceivedPackets > 0)
        {
            output << m_macDelaySumSeconds / static_cast<double>(m_macReceivedPackets);
        }
        else if (!m_macDelayEnabled && m_receivedPackets > 0)
        {
            output << m_delaySumSeconds / static_cast<double>(m_receivedPackets);
        }
        output << ',' << m_controlPackets << ',' << m_controlBytes
               << ',' << SocketAcceptedPackets() << ','
               << (m_macDelayEnabled ? "fixed_udp_mac_v1" : "fixed_udp_v2") << ','
               << (m_macDelayEnabled ? "source_mactx_to_destination_macrx" : "application_to_application")
               << ',';
        if (m_receivedPackets > 0)
        {
            output << m_delaySumSeconds / static_cast<double>(m_receivedPackets);
        }
        output << ',';
        if (m_macDelayEnabled && m_macReceivedPackets > 0)
        {
            output << m_macDelaySumSeconds / static_cast<double>(m_macReceivedPackets);
        }
        output << ',' << m_macTimings.size() << ',' << m_macReceivedPackets
               << ',' << m_macRepeatedTx << ',' << m_macDuplicateRx
               << ',' << TrackingErrorCount() << '\n';
    }

    // Optional validation artifact, written after Run(). Only first MAC arrivals
    // are included; each tracked data packet contributes at most one delay.
    void WriteMacPacketCsv(std::ostream& output) const
    {
        ValidateMacTracking();
        NS_ABORT_MSG_IF(!m_macDelayEnabled, "MAC delay is not connected.");
        output << "data_id,source_mac_entry_s,destination_mac_reception_s,mac_to_mac_delay_s\n"
               << std::setprecision(17);
        for (const auto& entry : m_macTimings)
        {
            const auto& timing = entry.second;
            if (timing.received)
            {
                output << entry.first << ',' << timing.tx.GetSeconds() << ','
                       << timing.rx.GetSeconds() << ','
                       << (timing.rx - timing.tx).GetSeconds() << '\n';
            }
        }
    }

private:
    std::string m_protocol;
    uint64_t m_sentPackets = 0;
    uint64_t m_receivedPackets = 0;
    double m_delaySumSeconds = 0.0;
    uint64_t m_controlPackets = 0;
    uint64_t m_controlBytes = 0;
    ns3::Ptr<ns3::UdpClient> m_source;
    uint32_t m_packetSize = 1024;

    struct MacTiming
    {
        ns3::Time tx;
        ns3::Time rx;
        bool received = false;
    };
    bool m_macDelayEnabled = false;
    std::unordered_map<uint64_t, MacTiming> m_macTimings;
    uint64_t m_macReceivedPackets = 0;
    uint64_t m_macRepeatedTx = 0;
    uint64_t m_macDuplicateRx = 0;
    uint64_t m_macRxWithoutStart = 0;
    uint64_t m_applicationRxMissingTag = 0;
    uint64_t m_applicationRxWithoutMac = 0;
    double m_macDelaySumSeconds = 0.0;

    uint64_t TrackingErrorCount() const
    {
        return m_macRxWithoutStart + m_applicationRxMissingTag + m_applicationRxWithoutMac;
    }

    void ValidateMacTracking() const
    {
        NS_ABORT_MSG_IF(m_macDelayEnabled && TrackingErrorCount() != 0,
                        "Incomplete MAC tracking: rx-without-start=" << m_macRxWithoutStart
                        << ", application-rx-missing-tag=" << m_applicationRxMissingTag
                        << ", application-rx-without-MAC=" << m_applicationRxWithoutMac
                        << ". Do not use this run's MAC delay results.");
    }

    void RecordSourceMacTx(ns3::Ptr<const ns3::Packet> packet)
    {
        UavMacDelayTrackingTag tag;
        if (!packet->PeekPacketTag(tag))
        {
            return; // Routing control packets and other unmarked traffic.
        }
        MacTiming timing;
        timing.tx = ns3::Simulator::Now();
        auto inserted = m_macTimings.emplace(tag.GetId(), timing);
        if (!inserted.second)
        {
            ++m_macRepeatedTx; // Preserve the first source MAC entry time.
        }
    }

    void RecordDestinationMacRx(ns3::Ptr<const ns3::Packet> packet)
    {
        UavMacDelayTrackingTag tag;
        if (!packet->PeekPacketTag(tag))
        {
            return;
        }
        auto found = m_macTimings.find(tag.GetId());
        if (found == m_macTimings.end())
        {
            ++m_macRxWithoutStart;
            return;
        }
        auto& timing = found->second;
        if (timing.received)
        {
            ++m_macDuplicateRx;
            return;
        }
        timing.rx = ns3::Simulator::Now();
        double delay = (timing.rx - timing.tx).GetSeconds();
        NS_ABORT_MSG_IF(delay < 0.0, "Negative MAC-to-MAC delay.");
        timing.received = true;
        ++m_macReceivedPackets;
        m_macDelaySumSeconds += delay;
    }

    uint64_t SocketAcceptedPackets() const
    {
        return m_source ? m_source->GetTotalTx() / m_packetSize : 0;
    }

    void RecordSent(ns3::Ptr<const ns3::Packet> packet,
                    const ns3::Address&,
                    const ns3::Address&)
    {
        // UdpClient fires TxWithAddresses for every generated attempt,
        // before Socket::Send, even if the socket subsequently rejects it.
        ++m_sentPackets;
        if (m_macDelayEnabled)
        {
            UavMacDelayTrackingTag previous;
            NS_ABORT_MSG_IF(packet->PeekPacketTag(previous),
                            "Generated packet already has a MAC tracking ID.");
            UavMacDelayTrackingTag tag;
            tag.SetId(m_sentPackets);
            packet->AddPacketTag(tag);
        }
    }

    void RecordReceived(ns3::Ptr<const ns3::Packet> packet,
                        const ns3::Address&,
                        const ns3::Address&)
    {
        // UdpClient carries SeqTsHeader rather than OnOff's SeqTsSizeHeader.
        ns3::SeqTsHeader header;
        NS_ABORT_MSG_IF(packet->GetSize() < header.GetSerializedSize(),
                        "Received packet is too small for the timestamp header.");
        packet->PeekHeader(header);
        double delay = (ns3::Simulator::Now() - header.GetTs()).GetSeconds();
        NS_ABORT_MSG_IF(delay < 0.0, "Negative packet delay.");
        ++m_receivedPackets;
        m_delaySumSeconds += delay;
        if (m_macDelayEnabled)
        {
            UavMacDelayTrackingTag tag;
            if (!packet->PeekPacketTag(tag))
            {
                ++m_applicationRxMissingTag;
                return;
            }
            auto found = m_macTimings.find(tag.GetId());
            if (found == m_macTimings.end() || !found->second.received)
            {
                ++m_applicationRxWithoutMac;
                return;
            }
            NS_ABORT_MSG_IF(found->second.rx > ns3::Simulator::Now(),
                            "MAC reception timestamp follows application reception.");
            NS_ABORT_MSG_IF(found->second.tx < header.GetTs(),
                            "MAC entry timestamp precedes application generation.");
        }
    }

    // Count AODV control traffic at IPv4, excluding loopback and MAC retries.
    void RecordIpv4Transmission(ns3::Ptr<const ns3::Packet> packet,
                                ns3::Ptr<ns3::Ipv4>,
                                uint32_t interface)
    {
        if (interface == 0)
        {
            return;
        }
        auto copy = packet->Copy();
        ns3::Ipv4Header ipHeader;
        if (copy->RemoveHeader(ipHeader) == 0 ||
            ipHeader.GetProtocol() != 17 || ipHeader.GetFragmentOffset() != 0)
        {
            return;
        }
        ns3::UdpHeader udpHeader;
        if (copy->GetSize() < udpHeader.GetSerializedSize())
        {
            return;
        }
        copy->PeekHeader(udpHeader);
        if (udpHeader.GetSourcePort() == 654 &&
            udpHeader.GetDestinationPort() == 654)
        {
            ++m_controlPackets;
            m_controlBytes += packet->GetSize();
        }
    }

    // Count UDP/698 packets, rather than individual OLSR messages bundled
    // inside them. Every outgoing forwarding hop is counted separately.
    void RecordOlsrTransmission(ns3::Ptr<const ns3::Packet> packet,
                                ns3::Ptr<ns3::Ipv4>,
                                uint32_t interface)
    {
        if (interface == 0)
        {
            return;
        }
        auto copy = packet->Copy();
        ns3::Ipv4Header ipHeader;
        if (copy->RemoveHeader(ipHeader) == 0 ||
            ipHeader.GetProtocol() != 17 || ipHeader.GetFragmentOffset() != 0)
        {
            return;
        }
        ns3::UdpHeader udpHeader;
        if (copy->GetSize() < udpHeader.GetSerializedSize())
        {
            return;
        }
        copy->PeekHeader(udpHeader);
        if (udpHeader.GetSourcePort() == 698 &&
            udpHeader.GetDestinationPort() == 698)
        {
            ++m_controlPackets;
            m_controlBytes += packet->GetSize();
        }
    }

    // Standalone DSR control packets only. Source-route headers carried
    // in data packets are deliberately excluded from this metric.
    void RecordDsrTransmission(ns3::Ptr<const ns3::Packet> packet,
                               ns3::Ptr<ns3::Ipv4>,
                               uint32_t interface)
    {
        if (interface == 0)
        {
            return;
        }
        auto copy = packet->Copy();
        ns3::Ipv4Header ipHeader;
        if (copy->RemoveHeader(ipHeader) == 0 ||
            ipHeader.GetProtocol() != 48 || ipHeader.GetFragmentOffset() != 0)
        {
            return;
        }
        ns3::dsr::DsrRoutingHeader dsrHeader;
        if (copy->GetSize() < dsrHeader.GetSerializedSize())
        {
            return;
        }
        copy->PeekHeader(dsrHeader);
        if (dsrHeader.GetMessageType() == 1)
        {
            ++m_controlPackets;
            m_controlBytes += packet->GetSize();
        }
    }
};

#endif
