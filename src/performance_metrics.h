#ifndef UAV_PERFORMANCE_METRICS_H
#define UAV_PERFORMANCE_METRICS_H

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/dsr-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"

#include <cstdint>
#include <ostream>
#include <string>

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
            output << "Average end-to-end delay: "
                   << m_delaySumSeconds / static_cast<double>(m_receivedPackets)
                   << " seconds\n";
        }
        else
        {
            output << "Average end-to-end delay: N/A (no packets received)\n";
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
        output << "protocol,uavs,duration_s,seed,run,"
                  "packets_sent,packets_received,pdr_pct,"
                  "mean_delay_s,control_tx_packets,control_ip_bytes,"
                  "packets_socket_accepted,measurement_version\n";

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
        if (m_receivedPackets > 0)
        {
            output << m_delaySumSeconds / static_cast<double>(m_receivedPackets);
        }
        output << ',' << m_controlPackets << ',' << m_controlBytes
               << ',' << SocketAcceptedPackets() << ",fixed_udp_v2\n";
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

    uint64_t SocketAcceptedPackets() const
    {
        return m_source ? m_source->GetTotalTx() / m_packetSize : 0;
    }

    void RecordSent(ns3::Ptr<const ns3::Packet>,
                    const ns3::Address&,
                    const ns3::Address&)
    {
        // UdpClient fires TxWithAddresses for every generated attempt,
        // before Socket::Send, even if the socket subsequently rejects it.
        ++m_sentPackets;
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
