using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;

public static class NetworkInfo
{
    // Adresse IPv4 Wi-Fi du casque (à passer au PC), "pas de Wi-Fi" si introuvable
    public static string LocalIPv4()
    {
        string fallback = null;
        try
        {
            foreach (var ni in NetworkInterface.GetAllNetworkInterfaces())
            {
                if (ni.OperationalStatus != OperationalStatus.Up) continue;
                foreach (var a in ni.GetIPProperties().UnicastAddresses)
                {
                    if (a.Address.AddressFamily != AddressFamily.InterNetwork || IPAddress.IsLoopback(a.Address))
                        continue;
                    if (ni.Name.StartsWith("wlan")) return a.Address.ToString();
                    fallback ??= a.Address.ToString();
                }
            }
        }
        catch (System.Exception) { }
        return fallback ?? "pas de Wi-Fi";
    }
}
