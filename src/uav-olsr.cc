// OLSR UAV simulation with 3D Random Waypoint mobility.

#include "ns3/olsr-module.h"
#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/mobility-module.h"
#include "ns3/network-module.h"
#include "ns3/wifi-module.h"

#include <iostream>
#include <fstream>
#include <iomanip>
#include <string>
#include "performance_metrics.h"

using namespace ns3;

// test stationary parameters
// Optional observation only: record PHY drops without changing radio settings.
static void
RecordWifiRxDrop(std::ostream* output,
                 uint32_t nodeId,
                 Ptr<const Packet> packet,
                 WifiPhyRxfailureReason reason)
{
    WifiMacHeader header;
    packet->PeekHeader(header);

    *output << std::setprecision(17)
            << Simulator::Now().GetSeconds() << ','
            << nodeId << ',' << packet->GetUid() << ','
            << packet->GetSize() << ',';

    if (header.IsData() || header.IsMgt())
    {
        *output << (header.IsData() ? "data" : "management") << ','
                << header.GetAddr2() << ',' << header.GetAddr1();
    }
    else
    {
        // Control frames do not all have a transmitter-address field.
        *output << "control,," << header.GetAddr1();
    }

    *output << ',';
    if (reason == UNKNOWN)
    {
        *output << "UNKNOWN";
    }
    else
    {
        *output << reason;
    }
    *output << '\n';
}

int main(int argc, char* argv[])
{
    // Simulation parameters
    uint32_t nUavs = 3;
    double simulationTime = 20.0;
    uint32_t runNumber = 1;

    // test stationary parameters
    bool stationary = false;
    bool wifiDiagnostics = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("nUavs", "Number of UAV nodes", nUavs);
    cmd.AddValue("simulationTime",
                 "Simulation duration in seconds",
                 simulationTime);
    cmd.AddValue("runNumber", "Random run number", runNumber);
    // test stationary parameters
    cmd.AddValue("stationary", "Use fixed positions for validation", stationary);
    cmd.AddValue("wifiDiagnostics", "Save Wi-Fi captures and PHY drop reasons",
                 wifiDiagnostics);
    cmd.Parse(argc, argv);

    RngSeedManager::SetSeed(12345);
    RngSeedManager::SetRun(runNumber);

    NS_ABORT_MSG_IF(nUavs < 2, "At least two UAV nodes are required.");
    NS_ABORT_MSG_IF(simulationTime <= 2.0,
                    "Simulation duration must exceed two seconds.");

    // Create nodes
    NodeContainer uavNodes;
    uavNodes.Create(nUavs);

    // Random starting positions and destination waypoints
    Ptr<RandomBoxPositionAllocator> positions =
        CreateObject<RandomBoxPositionAllocator>();

    positions->SetAttribute(
        "X",
        StringValue("ns3::UniformRandomVariable[Min=0.0|Max=2000.0]"));

    positions->SetAttribute(
        "Y",
        StringValue("ns3::UniformRandomVariable[Min=0.0|Max=2000.0]"));

    positions->SetAttribute(
        "Z",
        StringValue("ns3::UniformRandomVariable[Min=100.0|Max=200.0]"));

    MobilityHelper mobility;

    // test stationary parameters
    if (stationary)
    {
        Ptr<ListPositionAllocator> fixedPositions =
            CreateObject<ListPositionAllocator>();

        for (uint32_t i = 0; i < nUavs; ++i)
        {
            fixedPositions->Add(Vector(200.0 * i, 0.0, 150.0));
        }

        mobility.SetPositionAllocator(fixedPositions);
        mobility.SetMobilityModel("ns3::ConstantPositionMobilityModel");
    }
    else
    {
        // Default paper scenario: mobile UAVs.
        mobility.SetPositionAllocator(positions);
        mobility.SetMobilityModel(
            "ns3::RandomWaypointMobilityModel",
            "Speed",
            StringValue("ns3::UniformRandomVariable[Min=20.0|Max=30.0]"),
            "Pause",
            StringValue("ns3::ConstantRandomVariable[Constant=0.0]"),
            "PositionAllocator",
            PointerValue(positions));
    }

    mobility.Install(uavNodes);

    // Idealized wireless channel with a 250-meter cutoff
    YansWifiChannelHelper channel;
    channel.SetPropagationDelay(
        "ns3::ConstantSpeedPropagationDelayModel");
    channel.AddPropagationLoss(
        "ns3::RangePropagationLossModel",
        "MaxRange", DoubleValue(250.0));

    YansWifiPhyHelper phy;
    phy.SetChannel(channel.Create());

    // Configure ad hoc 802.11n Wi-Fi
    WifiHelper wifi;
    wifi.SetStandard(WIFI_STANDARD_80211n);
    wifi.SetRemoteStationManager(
        "ns3::ConstantRateWifiManager",
        "DataMode", StringValue("HtMcs0"),
        "ControlMode", StringValue("OfdmRate6Mbps"));

    phy.Set("ChannelSettings",
            StringValue("{0, 20, BAND_5GHZ, 0}"));
    phy.Set("TxPowerStart", DoubleValue(30.0));
    phy.Set("TxPowerEnd", DoubleValue(30.0));

    WifiMacHelper mac;
    mac.SetType("ns3::AdhocWifiMac");

    NetDeviceContainer devices =
        wifi.Install(phy, mac, uavNodes);

    // test stationary parameters
    // Keep observations separate from the performance metric counters.
    std::ofstream phyDropLog;
    if (wifiDiagnostics)
    {
        phyDropLog.open("olsr-phy-drops.csv");
        NS_ABORT_MSG_IF(!phyDropLog.is_open(),
                        "Could not open olsr-phy-drops.csv");
        phyDropLog << "time_s,receiver_node,packet_uid,size_bytes,"
                      "frame_type,transmitter_mac,receiver_mac,reason\n";

        phy.SetPcapDataLinkType(WifiPhyHelper::DLT_IEEE802_11_RADIO);
        phy.EnablePcapAll("olsr-wifi");

        for (uint32_t i = 0; i < devices.GetN(); ++i)
        {
            auto device = DynamicCast<WifiNetDevice>(devices.Get(i));
            NS_ABORT_MSG_IF(!device, "Expected a Wi-Fi device.");
            bool connected = device->GetPhy()->TraceConnectWithoutContext(
                "PhyRxDrop",
                MakeBoundCallback(&RecordWifiRxDrop,
                                  static_cast<std::ostream*>(&phyDropLog),
                                  device->GetNode()->GetId()));
            NS_ABORT_MSG_IF(!connected, "Could not connect Wi-Fi PHY drop trace.");
        }
    }

    // Install OLSR and the Internet stack
    OlsrHelper olsr;

    InternetStackHelper stack;
    stack.SetRoutingHelper(olsr);
    stack.Install(uavNodes);

    // Assign IP addresses
    Ipv4AddressHelper address;
    address.SetBase("10.1.1.0", "255.255.255.0");

    Ipv4InterfaceContainer interfaces = address.Assign(devices);

    uint16_t port = 9000;

    // UDP receiver on the last UAV
    PacketSinkHelper sink(
        "ns3::UdpSocketFactory",
        InetSocketAddress(Ipv4Address::GetAny(), port));

    ApplicationContainer receiverApps =
        sink.Install(uavNodes.Get(nUavs - 1));

    receiverApps.Start(Seconds(0.0));
    receiverApps.Stop(Seconds(simulationTime));

    // Fixed offered load: generate a packet every 8.192 ms regardless
    // of whether the current routing protocol has a usable route.
    UdpClientHelper sender(
        InetSocketAddress(interfaces.GetAddress(nUavs - 1), port));
    sender.SetAttribute("MaxPackets", UintegerValue(0));
    sender.SetAttribute("PacketSize", UintegerValue(1024));
    sender.SetAttribute("Interval", TimeValue(Seconds(1024.0 * 8.0 / 1000000.0)));

    ApplicationContainer senderApps =
        sender.Install(uavNodes.Get(0));

    senderApps.Start(Seconds(1.0));
    senderApps.Stop(Seconds(simulationTime - 1.0));

    std::cout << "Mobility mode: "
              << (stationary ? "stationary test" : "3D Random Waypoint")
              << '\n';

    // Run the simulation
    Simulator::Stop(Seconds(simulationTime));

    PerformanceMetrics metrics("OLSR");
    metrics.Connect(senderApps.Get(0), receiverApps.Get(0));
    metrics.ConnectOlsrOverhead(uavNodes); 
     
    Simulator::Run();

    // Print received UDP payload bytes
    Ptr<PacketSink> receiver =
        DynamicCast<PacketSink>(receiverApps.Get(0));

    std::cout << "Total UDP payload received: "
              << receiver->GetTotalRx()
              << " bytes" << std::endl;
    metrics.Report(std::cout);

    //Call from performance_metrics to record metrics into csv file
    std::string resultsFile =
        "olsr-" + std::to_string(nUavs) + "uavs-" +
        std::to_string(static_cast<uint64_t>(simulationTime * 1000)) +
        "ms-run" + std::to_string(runNumber) +
        (stationary ? "-stationary.csv" : ".csv");

    std::ofstream csv(resultsFile);
    NS_ABORT_MSG_IF(!csv.is_open(),
                    "Could not open results file: " << resultsFile);

    metrics.WriteCsv(csv, nUavs, simulationTime, runNumber);
    csv.close();

    std::cout << "Results saved to: " << resultsFile << '\n';

    Simulator::Destroy();
    if (wifiDiagnostics)
    {
        phyDropLog.close();
        std::cout << "Wi-Fi diagnostics saved: olsr-phy-drops.csv and "
                     "olsr-wifi-*.pcap\n";
    }
    return 0;
}
