// AODV UAV simulation with 3D Random Waypoint mobility.

#include "ns3/aodv-module.h"
#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/mobility-module.h"
#include "ns3/network-module.h"
#include "ns3/wifi-module.h"

#include <iostream>
#include <fstream>
#include <string>
#include "performance_metrics.h"

using namespace ns3;

int main(int argc, char* argv[])
{
    // Default similuation values for testing
    uint32_t nUavs = 3;
    double simulationTime = 20.0;
    uint32_t runNumber = 1;

    CommandLine cmd(__FILE__);
    cmd.AddValue("nUavs", "Number of UAV nodes", nUavs);
    cmd.AddValue("simulationTime",
                 "Simulation duration in seconds",
                 simulationTime);
    cmd.AddValue("runNumber", "Random run number", runNumber);
    cmd.Parse(argc, argv);

    RngSeedManager::SetSeed(12345);
    RngSeedManager::SetRun(runNumber);

    NS_ABORT_MSG_IF(nUavs < 2, "At least two UAV nodes are required.");
    NS_ABORT_MSG_IF(simulationTime <= 2.0,
                    "Simulation duration must exceed two seconds.");

    // Create nodes
    NodeContainer uavNodes;
    uavNodes.Create(nUavs);

    // Start at random position
    Ptr<RandomBoxPositionAllocator> positions =
        CreateObject<RandomBoxPositionAllocator>();

    // 3D Network Dimensions Parameter [2000x2000x200 m^3]
    positions->SetAttribute(
        "X",
        StringValue("ns3::UniformRandomVariable[Min=0.0|Max=2000.0]"));

    positions->SetAttribute(
        "Y",
        StringValue("ns3::UniformRandomVariable[Min=0.0|Max=2000.0]"));

    positions->SetAttribute(
        "Z",
        StringValue("ns3::UniformRandomVariable[Min=100.0|Max=200.0]"));

    // UAV Fly Speed Parameter [20 - 30 m/s]
    MobilityHelper mobility;
    mobility.SetPositionAllocator(positions);

    mobility.SetMobilityModel(
        "ns3::RandomWaypointMobilityModel",
        "Speed",
        StringValue("ns3::UniformRandomVariable[Min=20.0|Max=30.0]"),
        "Pause",
        StringValue("ns3::ConstantRandomVariable[Constant=0.0]"),
        "PositionAllocator",
        PointerValue(positions));

    mobility.Install(uavNodes);

    // UAV Transmission Radius maxed at 250m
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

    // 20 Mhz channel, addign 5GHz frequency band (not mentioned in paper)
    phy.Set("ChannelSettings",
            StringValue("{0, 20, BAND_5GHZ, 0}"));
    phy.Set("TxPowerStart", DoubleValue(30.0));
    phy.Set("TxPowerEnd", DoubleValue(30.0));

    WifiMacHelper mac;
    mac.SetType("ns3::AdhocWifiMac");

    NetDeviceContainer devices =
        wifi.Install(phy, mac, uavNodes);

    // Install AODV and the Internet stack
    AodvHelper aodv;

    InternetStackHelper stack;
    stack.SetRoutingHelper(aodv);
    stack.Install(uavNodes);

    // Assign IP addresses
    Ipv4AddressHelper address;
    address.SetBase("10.1.1.0", "255.255.255.0");

    Ipv4InterfaceContainer interfaces = address.Assign(devices);

    uint16_t port = 9000;

    // create UDP receiver on the last UAV (Paper didn't specify pair
    // so this implmentation does one continuous chain from first UAV to last)
    PacketSinkHelper sink(
        "ns3::UdpSocketFactory",
        InetSocketAddress(Ipv4Address::GetAny(), port));

    ApplicationContainer receiverApps =
        sink.Install(uavNodes.Get(nUavs - 1));

    receiverApps.Start(Seconds(0.0));
    receiverApps.Stop(Seconds(simulationTime));

    // Fixed interval: generate a packet every 8.192 ms regardless
    // of whether the current routing protocol has a usable route.
    UdpClientHelper sender(
        InetSocketAddress(interfaces.GetAddress(nUavs - 1), port));
    sender.SetAttribute("MaxPackets", UintegerValue(0));
    sender.SetAttribute("PacketSize", UintegerValue(1024));
    // Interval between generating packets (bytes * 8 bits per byte / 1mbps)
    sender.SetAttribute("Interval", TimeValue(Seconds(1024.0 * 8.0 / 1000000.0)));

    ApplicationContainer senderApps =
        sender.Install(uavNodes.Get(0));

    senderApps.Start(Seconds(1.0));
    senderApps.Stop(Seconds(simulationTime - 1.0));

    // Run the simulation
    Simulator::Stop(Seconds(simulationTime));

    PerformanceMetrics metrics("AODV");
    metrics.Connect(senderApps.Get(0), receiverApps.Get(0));
    metrics.ConnectMacDelay(devices.Get(0), devices.Get(nUavs - 1));
    metrics.ConnectAodvOverhead(uavNodes); 
     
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
        "aodv-" + std::to_string(nUavs) + "uavs-" +
        std::to_string(static_cast<uint64_t>(simulationTime * 1000)) +
        "ms-run" + std::to_string(runNumber) + ".csv";

    std::ofstream csv(resultsFile);
    NS_ABORT_MSG_IF(!csv.is_open(),
                    "Could not open results file: " << resultsFile);

    metrics.WriteCsv(csv, nUavs, simulationTime, runNumber);
    csv.close();

    std::cout << "Results saved to: " << resultsFile << '\n';

    Simulator::Destroy();
    return 0;
}