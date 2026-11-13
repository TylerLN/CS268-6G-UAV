// DSR UAV simulation with 3D Random Waypoint mobility.

#include "ns3/dsr-module.h"
#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/mobility-module.h"
#include "ns3/network-module.h"
#include "ns3/wifi-module.h"

#include <iostream>
#include <fstream>
#include <string>
// testing overhead - disconnectioned/routing failur
#include <cmath>
#include <iomanip>
#include <memory>
#include <queue>
#include <vector>
#include "performance_metrics.h"

using namespace ns3;

// testing overhead - disconnectioned/routing failur
// This observes a 3D distance graph, not the DSR route cache or Wi-Fi success.
// An edge means distance <= the channel's configured 250 m cutoff.
// A geometric path can still fail due to routing, interference, or queue drops.
class ConnectivityDiagnostics
{
public:
    ConnectivityDiagnostics(NodeContainer nodes,
                            Ptr<PacketSink> receiver,
                            double rangeMeters,
                            double stopSeconds,
                            double intervalSeconds)
        : m_nodes(nodes),
          m_receiver(receiver),
          m_range(rangeMeters),
          m_stop(Seconds(stopSeconds)),
          m_interval(Seconds(intervalSeconds)),
          m_csv("dsr-connectivity.csv")
    {
        NS_ABORT_MSG_IF(!m_csv.is_open(), "Could not open dsr-connectivity.csv");
        m_csv << "time_s,source_index,destination_index,direct_distance_m,"
                 "geometric_path_exists,minimum_hops,receiver_total_payload_bytes\n";
        m_csv << std::setprecision(12);
    }

    void Sample()
    {
        // Only sample while the application generates traffic: [1, T - 1).
        if (Simulator::Now() >= m_stop)
        {
            return;
        }
        const uint32_t count = m_nodes.GetN();
        std::vector<Vector> positions;
        for (uint32_t i = 0; i < count; ++i)
        {
            positions.push_back(m_nodes.Get(i)->GetObject<MobilityModel>()->GetPosition());
        }
        // Breadth-first search finds the shortest geometric hop count.
        std::vector<int> hops(count, -1);
        std::queue<uint32_t> pending;
        hops[0] = 0;
        pending.push(0);
        while (!pending.empty())
        {
            const uint32_t current = pending.front();
            pending.pop();
            for (uint32_t next = 0; next < count; ++next)
            {
                if (hops[next] < 0 && Distance(positions[current], positions[next]) <= m_range)
                {
                    hops[next] = hops[current] + 1;
                    pending.push(next);
                }
            }
        }
        const bool reachable = hops[count - 1] >= 0;
        ++m_samples;
        if (reachable)
        {
            ++m_connectedSamples;
        }
        m_csv << Simulator::Now().GetSeconds() << ",0," << count - 1 << ','
              << Distance(positions.front(), positions.back()) << ','
              << (reachable ? 1 : 0) << ',' << hops[count - 1] << ','
              << m_receiver->GetTotalRx() << '\n';
        if (Simulator::Now() + m_interval < m_stop)
        {
            Simulator::Schedule(m_interval, &ConnectivityDiagnostics::Sample, this);
        }
    }

    void Report()
    {
        m_csv.close();
        std::cout << "Connectivity diagnostics saved to: dsr-connectivity.csv\n"
                  << "Samples with a geometric path: " << m_connectedSamples
                  << " / " << m_samples;
        if (m_samples > 0)
        {
            std::cout << " (" << 100.0 * m_connectedSamples / m_samples << "%)";
        }
        std::cout << "\nSample fraction is not a packet-delivery ceiling or an exact time fraction.\n";
    }

private:
    static double Distance(const Vector& a, const Vector& b)
    {
        const double dx = a.x - b.x;
        const double dy = a.y - b.y;
        const double dz = a.z - b.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    NodeContainer m_nodes;
    Ptr<PacketSink> m_receiver;
    double m_range;
    Time m_stop;
    Time m_interval;
    std::ofstream m_csv;
    uint64_t m_samples = 0;
    uint64_t m_connectedSamples = 0;
};

int main(int argc, char* argv[])
{
    // Simulation parameters
    uint32_t nUavs = 3;
    double simulationTime = 20.0;
    uint32_t runNumber = 1;

    // test stationary parameters
    bool stationary = false;

    // testing overhead - disconnectioned/routing failur
    bool connectivityDiagnostics = false;
    double connectivityInterval = 1.0;
    const double transmissionRange = 250.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("nUavs", "Number of UAV nodes", nUavs);
    cmd.AddValue("simulationTime",
                 "Simulation duration in seconds",
                 simulationTime);
    cmd.AddValue("runNumber", "Random run number", runNumber);
    // test stationary parameters
    cmd.AddValue("stationary", "Use fixed positions for validation", stationary);
    // testing overhead - disconnectioned/routing failur
    cmd.AddValue("connectivityDiagnostics", "Record sampled geometric connectivity", connectivityDiagnostics);
    cmd.AddValue("connectivityInterval", "Connectivity sampling interval in seconds", connectivityInterval);
    cmd.Parse(argc, argv);

    RngSeedManager::SetSeed(12345);
    RngSeedManager::SetRun(runNumber);

    NS_ABORT_MSG_IF(nUavs < 2, "At least two UAV nodes are required.");
    NS_ABORT_MSG_IF(simulationTime <= 2.0,
                    "Simulation duration must exceed two seconds.");
    // testing overhead - disconnectioned/routing failur
    NS_ABORT_MSG_IF(connectivityDiagnostics &&
                        (!std::isfinite(connectivityInterval) || connectivityInterval < 0.001),
                    "Connectivity interval must be finite and at least 0.001 seconds.");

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
        // testing overhead - disconnectioned/routing failur
        "MaxRange", DoubleValue(transmissionRange));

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

    // Install the Internet stack before attaching DSR.
    InternetStackHelper stack;
    stack.Install(uavNodes);

    ns3::DsrHelper dsr;
    ns3::DsrMainHelper dsrMain;
    dsrMain.Install(dsr, uavNodes);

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

    PerformanceMetrics metrics("DSR");
    metrics.Connect(senderApps.Get(0), receiverApps.Get(0));
    metrics.ConnectDsrOverhead(uavNodes); 

    // testing overhead - disconnectioned/routing failur
    // No random values are drawn by this optional observer.
    // Its lifetime covers all scheduled samples and the simulation cleanup.
    std::unique_ptr<ConnectivityDiagnostics> connectivity;
    if (connectivityDiagnostics)
    {
        connectivity = std::make_unique<ConnectivityDiagnostics>(
            uavNodes,
            DynamicCast<PacketSink>(receiverApps.Get(0)),
            transmissionRange,
            simulationTime - 1.0,
            connectivityInterval);
        Simulator::Schedule(Seconds(1.0),
                            &ConnectivityDiagnostics::Sample,
                            connectivity.get());
    }
     
    Simulator::Run();

    // Print received UDP payload bytes
    Ptr<PacketSink> receiver =
        DynamicCast<PacketSink>(receiverApps.Get(0));

    std::cout << "Total UDP payload received: "
              << receiver->GetTotalRx()
              << " bytes" << std::endl;
    metrics.Report(std::cout);

    // testing overhead - disconnectioned/routing failur
    if (connectivity)
    {
        connectivity->Report();
    }

    //Call from performance_metrics to record metrics into csv file
    std::string resultsFile =
        "dsr-" + std::to_string(nUavs) + "uavs-" +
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
    return 0;
}
